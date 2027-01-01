#include "if_only_oracle_test.h"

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
#include "../src/ent/if_only_board.h"
#include "../src/ent/if_only_move.h"
#include "../src/ent/klv.h"
#include "../src/ent/kwg.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/kwg_maker.h"
#include "../src/impl/move_gen.h"
#include "../src/str/move_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef MAGPIE_BIG

// A brute-force judge of the turns of If Only and Lonify, written from the
// rules alone:
//
// - A turn is a swap or none, and then a placement, an exchange or a pass.
// - A swap gives the real tile of the letter that a fake blank stands for, and
//   takes the tile under it, which the rest of the turn can use.
// - A placement can play one tile that is not a blank upside down, as a fake
//   blank for any letter, if the whole play scores at least 50.
//
// The words are the lexicon's, in any order of their letters for Lonify. From
// the engine come only the letters, tiles and bonus squares on the board, the
// racks, the letter scores, the leave values and how many tiles are in the bag.
// The equity of a play is what static_eval.h says: its score and the value of
// its leave, or with an empty bag the tiles left on either rack, and for the
// first play a little less for vowels beside bonus squares.
//
// There are two parts that check each other. The search lists the turns of a
// position. The verdict on a single turn lays it on the board, reads each word
// that it makes, and adds up what they score. Every turn listed gets one, and
// so does every turn that the generator lists.
//
// The brute force is checked against the plays of the games without flips and
// swaps too: a flip is a play of the rack with a blank in place of the tile,
// and a swap is another position. See compare_with_composed.

enum {
  JUDGE_KEY_WORDS = 3,
  JUDGE_KEY_LETTERS = JUDGE_KEY_WORDS * 8,
  // Added to a blanked letter in a set of tiles for the flipped tile. A letter
  // is less than this.
  JUDGE_FLIP_BIT = 0x40,
  JUDGE_NUM_TILE_SETS = 1 << RACK_SIZE,
  JUDGE_MIN_FLIP_SCORE = 50,
  // Half of the 0.7 points that OPENING_HOTSPOT_PENALTY is.
  JUDGE_OPENING_PENALTY = -350,
  JUDGE_STUCK_PENALTY = 10000,
  // Longer lists of turns are not asked of the generator, and only the best
  // turn is compared.
  JUDGE_MAX_LISTED = 1200000,
  JUDGE_MAX_LISTED_ORDERS = 400000,
  // For turns that should not be there.
  JUDGE_EXTRA_CAPACITY = 5000,
  // Longer lists are left out of the checks of the other ways to record.
  JUDGE_MAX_OTHER_RECORDS = 30000,
  // The first few failures of each kind are printed.
  JUDGE_MAX_PRINTED = 4,
  JUDGE_MAX_FAILURE_KINDS = 24,
  JUDGE_FAILURE_LENGTH = 100,
  JUDGE_MAX_TURNS = 200,
  JUDGE_NUM_CARRY_BOARDS = 5,
  JUDGE_CARRY_BUCKETS = 256,
  JUDGE_NUM_VALIDATED = 150,
  JUDGE_RACKS_PER_POSITION = 8,
  JUDGE_MAX_SMALL_RACK = 5,
  JUDGE_NUM_SPEC_FIELDS = 7,
  // Those of the cases file that test a move in either variant.
  JUDGE_MIN_CASE_MOVES = 90,
  // The right list, and four with something wrong.
  JUDGE_NUM_LIST_FAULTS = 5,
  JUDGE_NUM_POSITIONS = 7,
};

#define JUDGE_INFEASIBLE INT64_MIN
#define JUDGE_VALUE_UNIT (INT64_C(1) << 24)
#define JUDGE_CASES_FILENAME "test/if_only_cases.txt"
#define JUDGE_SPEC_PREFIX "judge_"
#define JUDGE_SETTINGS                                                         \
  "set -s1 equity -s2 equity -r1 all -r2 all -numplays 1 -threads 1 "

static_assert(BOARD_DIM <= JUDGE_KEY_LETTERS, "a word must fit in a key");
static_assert(RACK_SIZE <= BOARD_DIM, "an exchange must fit in a turn");

// ---------------------------------------------------------------------------
// Words

// The next letters of a prefix are a list of siblings.
typedef struct JudgeNode {
  int first_child;
  int next_sibling;
  MachineLetter letter;
  bool ends_word;
} JudgeNode;

// The sorted letters of a word.
typedef struct JudgeKey {
  uint64_t parts[JUDGE_KEY_WORDS];
} JudgeKey;

typedef struct JudgeWords {
  // For words that are spelled, a tree of their letters, whose root is first.
  JudgeNode *nodes;
  int num_nodes;
  int nodes_capacity;
  // For words in any order, an open addressed set of their sorted letters. No
  // key is all zero.
  JudgeKey *keys;
  uint64_t slot_mask;
} JudgeWords;

static int find_child(const JudgeWords *words, int node_idx,
                      MachineLetter letter) {
  int child_idx = words->nodes[node_idx].first_child;
  while (child_idx != 0 && words->nodes[child_idx].letter != letter) {
    child_idx = words->nodes[child_idx].next_sibling;
  }
  return child_idx;
}

static void add_spelled_word(JudgeWords *words, const MachineLetter *letters,
                             int length) {
  int node_idx = 0;
  for (int letter_idx = 0; letter_idx < length; letter_idx++) {
    int child_idx = find_child(words, node_idx, letters[letter_idx]);
    if (child_idx == 0) {
      if (words->num_nodes == words->nodes_capacity) {
        words->nodes_capacity *= 2;
        words->nodes = realloc_or_die(
            words->nodes, sizeof(JudgeNode) * (size_t)words->nodes_capacity);
      }
      child_idx = words->num_nodes++;
      words->nodes[child_idx] =
          (JudgeNode){.next_sibling = words->nodes[node_idx].first_child,
                      .letter = letters[letter_idx]};
      words->nodes[node_idx].first_child = child_idx;
    }
    node_idx = child_idx;
  }
  words->nodes[node_idx].ends_word = true;
}

static JudgeKey make_key(const MachineLetter *sorted_letters, int length) {
  uint8_t bytes[JUDGE_KEY_LETTERS] = {0};
  assert(length <= JUDGE_KEY_LETTERS);
  for (int letter_idx = 0; letter_idx < length; letter_idx++) {
    bytes[letter_idx] = sorted_letters[letter_idx];
  }
  JudgeKey key;
  memcpy(key.parts, bytes, sizeof(bytes));
  return key;
}

// The slot of the key, or the empty one where it would go.
static uint64_t find_slot(const JudgeWords *words, const JudgeKey *key) {
  uint64_t hash = 0;
  for (int part_idx = 0; part_idx < JUDGE_KEY_WORDS; part_idx++) {
    hash = (hash ^ key->parts[part_idx]) * UINT64_C(0xD6E8FEB86659FD93);
    hash ^= hash >> 32;
  }
  uint64_t slot = hash & words->slot_mask;
  while (words->keys[slot].parts[0] != 0 &&
         memcmp(&words->keys[slot], key, sizeof(JudgeKey)) != 0) {
    slot = (slot + 1) & words->slot_mask;
  }
  return slot;
}

static void insert_in_order(MachineLetter *letters, int length,
                            MachineLetter letter) {
  int letter_idx = length;
  while (letter_idx > 0 && letters[letter_idx - 1] > letter) {
    letters[letter_idx] = letters[letter_idx - 1];
    letter_idx--;
  }
  letters[letter_idx] = letter;
}

static bool has_sorted_letters(const JudgeWords *words,
                               const MachineLetter *sorted_letters,
                               int length) {
  const JudgeKey key = make_key(sorted_letters, length);
  return words->keys[find_slot(words, &key)].parts[0] != 0;
}

// Whether the letters, none blanked, are a word in this order, or in any for
// words in any order.
static bool is_judge_word(const JudgeWords *words, bool in_any_order,
                          const MachineLetter *letters, int length) {
  if (in_any_order) {
    MachineLetter sorted_letters[BOARD_DIM] = {0};
    for (int letter_idx = 0; letter_idx < length; letter_idx++) {
      insert_in_order(sorted_letters, letter_idx, letters[letter_idx]);
    }
    return has_sorted_letters(words, sorted_letters, length);
  }
  int node_idx = 0;
  for (int letter_idx = 0; letter_idx < length; letter_idx++) {
    node_idx = find_child(words, node_idx, letters[letter_idx]);
    if (node_idx == 0) {
      return false;
    }
  }
  return words->nodes[node_idx].ends_word;
}

static JudgeWords *create_words(const char *data_paths, const char *lexicon,
                                bool in_any_order) {
  ErrorStack *error_stack = error_stack_create();
  KWG *kwg = kwg_create(data_paths, lexicon, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    log_fatal("no words to judge by: cannot load %s", lexicon);
  }
  error_stack_destroy(error_stack);
  DictionaryWordList *list = dictionary_word_list_create();
  kwg_write_words(kwg, kwg_get_dawg_root_node_index(kwg), list, NULL);
  const int num_words = dictionary_word_list_get_count(list);
  assert(num_words > 0);
  JudgeWords *words = calloc_or_die(1, sizeof(JudgeWords));
  if (in_any_order) {
    uint64_t num_slots = 1;
    while (num_slots < (uint64_t)num_words * 2) {
      num_slots *= 2;
    }
    words->keys = calloc_or_die(num_slots, sizeof(JudgeKey));
    words->slot_mask = num_slots - 1;
  } else {
    words->nodes_capacity = 1024;
    words->nodes =
        malloc_or_die(sizeof(JudgeNode) * (size_t)words->nodes_capacity);
    words->nodes[0] = (JudgeNode){0};
    words->num_nodes = 1;
  }
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    const DictionaryWord *word = dictionary_word_list_get_word(list, word_idx);
    const int length = dictionary_word_get_length(word);
    if (length > BOARD_DIM) {
      continue;
    }
    if (in_any_order) {
      MachineLetter letters[BOARD_DIM] = {0};
      for (int letter_idx = 0; letter_idx < length; letter_idx++) {
        insert_in_order(letters, letter_idx,
                        dictionary_word_get_word(word)[letter_idx]);
      }
      const JudgeKey key = make_key(letters, length);
      words->keys[find_slot(words, &key)] = key;
    } else {
      add_spelled_word(words, dictionary_word_get_word(word), length);
    }
  }
  dictionary_word_list_destroy(list);
  kwg_destroy(kwg);
  return words;
}

static void destroy_words(JudgeWords *words) {
  free(words->nodes);
  free(words->keys);
  free(words);
}

// ---------------------------------------------------------------------------
// Turns

// What a turn does. All of it is bytes, with zeros for what a turn does not
// have, so that two are the same turn if their bytes are.
typedef struct TurnId {
  uint8_t type;
  // Zeros for no swap, as neither tile can be a blank.
  uint8_t swap_row;
  uint8_t swap_col;
  uint8_t swap_given;
  uint8_t swap_taken;
  // The word's first square, played through or not, and its length.
  uint8_t dir;
  uint8_t row;
  uint8_t col;
  uint8_t length;
  uint8_t num_tiles;
  // Zeros for no flip.
  uint8_t flipped_index;
  uint8_t flipped_tile;
  // The letters placed, blanked for a blank of either kind and 0 where one is
  // played through, or the tiles exchanged, in order.
  MachineLetter tiles[BOARD_DIM];
} TurnId;

typedef struct JudgeTurn {
  Equity equity;
  Equity score;
  TurnId id;
} JudgeTurn;

typedef struct TurnList {
  JudgeTurn *turns;
  int count;
  int capacity;
} TurnList;

static void add_to_list(TurnList *list, const JudgeTurn *turn) {
  if (list->count == list->capacity) {
    list->capacity = list->capacity * 2 + 1024;
    list->turns =
        realloc_or_die(list->turns, sizeof(JudgeTurn) * (size_t)list->capacity);
  }
  list->turns[list->count++] = *turn;
}

static JudgeTurn turn_from_move(const Move *move) {
  JudgeTurn turn = {.equity = move_get_equity(move),
                    .score = move_get_score(move),
                    .id = {.type = (uint8_t)move_get_type(move)}};
  TurnId *id = &turn.id;
  const IfOnlyMove if_only = move_get_if_only(move);
  if (if_only_move_has_swap(if_only)) {
    id->swap_row = if_only.swap_row;
    id->swap_col = if_only.swap_col;
    id->swap_given = if_only.swap_given_tile;
    id->swap_taken = if_only.swap_taken_tile;
  }
  if (move_get_type(move) == GAME_EVENT_PASS) {
    return turn;
  }
  id->num_tiles = (uint8_t)move_get_tiles_played(move);
  id->length = (uint8_t)move_get_tiles_length(move);
  assert(id->length <= BOARD_DIM);
  for (int offset = 0; offset < id->length; offset++) {
    id->tiles[offset] = move_get_tile(move, offset);
  }
  if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
    id->dir = (uint8_t)move_get_dir(move);
    id->row = (uint8_t)move_get_row_start(move);
    id->col = (uint8_t)move_get_col_start(move);
    if (if_only_move_has_flip(if_only)) {
      id->flipped_index = if_only.flipped_index;
      id->flipped_tile = if_only.flipped_tile;
    }
  }
  return turn;
}

static void turn_to_move(const JudgeTurn *turn, Move *move) {
  const TurnId *id = &turn->id;
  move_set_as_pass(move);
  move_set_type(move, (game_event_t)id->type);
  move_set_equity(move, turn->equity);
  move_set_score(move, turn->score);
  move_set_row_start(move, id->row);
  move_set_col_start(move, id->col);
  move_set_dir(move, id->dir);
  move_set_tiles_played(move, id->num_tiles);
  move_set_tiles_length(move, id->length);
  for (int offset = 0; offset < id->length; offset++) {
    move_set_tile(move, id->tiles[offset], offset);
  }
  move_set_if_only(move, (IfOnlyMove){
                             .flipped_tile = id->flipped_tile,
                             .flipped_index = id->flipped_index,
                             .swap_taken_tile = id->swap_taken,
                             .swap_given_tile = id->swap_given,
                             .swap_row = id->swap_row,
                             .swap_col = id->swap_col,
                             .names_blanks = true,
                         });
}

static bool turn_has_swap(const JudgeTurn *turn) {
  return turn->id.swap_taken != 0;
}

static bool turn_has_flip(const JudgeTurn *turn) {
  return turn->id.flipped_tile != 0;
}

// ---------------------------------------------------------------------------
// Positions

typedef struct JudgeSquare {
  // 0 for none, and blanked for a blank of either kind.
  MachineLetter letter;
  // The tile under a fake blank, or 0.
  MachineLetter tile_under;
  bool is_brick;
  int8_t letter_multiplier;
  int8_t word_multiplier;
} JudgeSquare;

typedef struct JudgePosition {
  JudgeSquare squares[BOARD_DIM][BOARD_DIM];
  int rack[MACHINE_LETTER_MAX_VALUE];
} JudgePosition;

typedef struct JudgePlacement {
  uint8_t dir;
  uint8_t row;
  uint8_t col;
  uint8_t length;
  uint8_t num_tiles;
  uint8_t num_through;
  // The empty squares, as offsets into the word.
  uint8_t offsets[RACK_SIZE];
  // The letters played through, sorted.
  MachineLetter through[BOARD_DIM];
} JudgePlacement;

// Tiles for a placement of words in any order, sorted: letters, blanked for a
// real blank, and with JUDGE_FLIP_BIT too for the flipped tile.
typedef struct JudgeTiles {
  MachineLetter tiles[RACK_SIZE];
} JudgeTiles;

typedef struct Judge {
  JudgeWords *words_by_player[2];
  bool words_are_in_any_order;
  // Not in the variants without them, which the generator is also compared in.
  bool allows_flips;
  // Whether each order of the tiles is a turn of its own, as it is but for
  // words in any order from a wordmap, where the list has the best order.
  bool lists_every_order;

  // The game's position, and the same after the swap that starts the turns
  // looked at.
  const Game *game;
  const JudgeWords *words;
  const LetterDistribution *ld;
  int ld_size;
  const KLV *klv;
  bool sorts_by_equity;
  bool is_opening;
  bool opening_is_symmetric;
  int start_row;
  int start_col;
  int bag_count;
  int opp_rack_count;
  Equity opp_rack_score;
  Equity bingo_bonus;
  JudgePosition start;
  JudgePosition position;
  TurnId swap;
  int rack_total;

  // The tiles of the turn being judged, 0 elsewhere.
  MachineLetter placed[BOARD_DIM][BOARD_DIM];
  // By the main word's direction: the letters that the word across it, if any,
  // allows.
  uint64_t allowed_letters[2][BOARD_DIM][BOARD_DIM];
  JudgePlacement *placements;
  int num_placements;
  JudgeTiles *tile_choices;
  int num_tile_choices;
  int tile_choices_capacity;

  // The turns found.
  bool keeps_turns;
  TurnList turns;
  // Counts turns past JUDGE_MAX_LISTED too.
  int64_t num_turns;
  JudgeTurn best;
  int64_t num_flips;
  int64_t num_flips_of_exactly_50;
  int64_t num_flips_of_49;
} Judge;

// What is wrong with a turn.
typedef enum {
  VERDICT_LEGAL,
  VERDICT_BAD_SWAP,
  VERDICT_BAD_SHAPE,
  VERDICT_DISCONNECTED,
  VERDICT_NOT_IN_RACK,
  VERDICT_BAD_FLIP,
  VERDICT_NOT_A_WORD,
  VERDICT_SHORT_FLIP,
  VERDICT_LISTED_THE_OTHER_WAY,
  VERDICT_NO_EXCHANGE,
} verdict_t;

static const char *const verdict_names[] = {
    "legal",
    "a swap that can't be made",
    "a play that doesn't fit the board",
    "a play that touches nothing",
    "tiles that are not on the rack",
    "a flip that can't be made",
    "not a word",
    "a flip of less than 50 points",
    "a play that is listed in the other direction",
    "an exchange that is not allowed",
};

static bool is_open_square(const Judge *judge, int row, int col) {
  return row >= 0 && row < BOARD_DIM && col >= 0 && col < BOARD_DIM &&
         !judge->position.squares[row][col].is_brick;
}

// The letter on a square, with the turn's tiles on the board, or 0 for none.
static MachineLetter get_letter(const Judge *judge, int row, int col) {
  if (!is_open_square(judge, row, col)) {
    return 0;
  }
  const MachineLetter letter = judge->position.squares[row][col].letter;
  return letter != 0 ? letter : judge->placed[row][col];
}

static Equity get_tile_score(const Judge *judge, MachineLetter tile) {
  return get_is_blanked(tile) ? 0 : ld_get_score(judge->ld, tile);
}

// Reads the word through a square into letters, none blanked, and returns its
// length. Its score counts the bonus squares under the turn's tiles.
static int read_word(const Judge *judge, int row, int col, int dir,
                     MachineLetter *letters, Equity *score) {
  const int row_step = dir == BOARD_VERTICAL_DIRECTION ? 1 : 0;
  const int col_step = 1 - row_step;
  while (get_letter(judge, row - row_step, col - col_step) != 0) {
    row -= row_step;
    col -= col_step;
  }
  int length = 0;
  Equity sum = 0;
  int word_multiplier = 1;
  for (;; row += row_step, col += col_step) {
    const MachineLetter letter = get_letter(judge, row, col);
    if (letter == 0) {
      break;
    }
    Equity tile_score = get_tile_score(judge, letter);
    const JudgeSquare *square = &judge->position.squares[row][col];
    if (square->letter == 0) {
      tile_score *= square->letter_multiplier;
      word_multiplier *= square->word_multiplier;
    }
    sum += tile_score;
    letters[length++] = get_unblanked_machine_letter(letter);
  }
  *score = sum * word_multiplier;
  return length;
}

// What a vowel on a square costs the first play.
static Equity get_opening_penalty(const Judge *judge, int row, int col,
                                  int dir) {
  Equity penalty = 0;
  for (int side = -1; side <= 1; side += 2) {
    const int side_row = dir == BOARD_VERTICAL_DIRECTION ? row : row + side;
    const int side_col = dir == BOARD_VERTICAL_DIRECTION ? col + side : col;
    if (is_open_square(judge, side_row, side_col)) {
      const JudgeSquare *square = &judge->position.squares[side_row][side_col];
      penalty += JUDGE_OPENING_PENALTY * ((square->letter_multiplier - 1) +
                                          (square->word_multiplier - 1));
    }
  }
  return penalty;
}

// What the tiles left on the rack add to a turn's equity.
static Equity get_leave_equity(const Judge *judge, const int *used,
                               bool is_exchange) {
  Rack leave;
  rack_set_dist_size_and_reset(&leave, judge->ld_size);
  Equity leave_score = 0;
  int leave_count = 0;
  for (int ml = 0; ml < judge->ld_size; ml++) {
    const int count = judge->position.rack[ml] - used[ml];
    if (count > 0) {
      rack_add_letters(&leave, (MachineLetter)ml, count);
      leave_score += count * ld_get_score(judge->ld, (MachineLetter)ml);
      leave_count += count;
    }
  }
  if (judge->bag_count > 0 || is_exchange) {
    return leave_count == 0 ? 0 : klv_get_leave_value(judge->klv, &leave);
  }
  return leave_count == 0 ? 2 * judge->opp_rack_score
                          : -2 * leave_score - JUDGE_STUCK_PENALTY;
}

// Lays the turn's tiles, and counts the ones used.
static verdict_t lay_tiles(Judge *judge, const TurnId *id, int *used) {
  const int row_step = id->dir == BOARD_VERTICAL_DIRECTION ? 1 : 0;
  const int col_step = 1 - row_step;
  if (id->length < 2 ||
      get_letter(judge, id->row - row_step, id->col - col_step) != 0) {
    return VERDICT_BAD_SHAPE;
  }
  int num_tiles = 0;
  bool flip_is_blank = false;
  for (int offset = 0; offset < id->length; offset++) {
    const int row = id->row + offset * row_step;
    const int col = id->col + offset * col_step;
    if (!is_open_square(judge, row, col)) {
      return VERDICT_BAD_SHAPE;
    }
    const MachineLetter tile = id->tiles[offset];
    const bool is_through = judge->position.squares[row][col].letter != 0;
    if (is_through != (tile == 0)) {
      return VERDICT_BAD_SHAPE;
    }
    if (is_through) {
      continue;
    }
    num_tiles++;
    judge->placed[row][col] = tile;
    if (!get_is_blanked(tile)) {
      used[tile]++;
    } else if (id->flipped_tile != 0 && offset == id->flipped_index) {
      flip_is_blank = true;
      used[id->flipped_tile]++;
    } else {
      used[BLANK_MACHINE_LETTER]++;
    }
  }
  if (num_tiles == 0 || num_tiles != id->num_tiles ||
      get_letter(judge, id->row + id->length * row_step,
                 id->col + id->length * col_step) != 0) {
    return VERDICT_BAD_SHAPE;
  }
  if ((id->flipped_tile != 0) != flip_is_blank) {
    return VERDICT_BAD_FLIP;
  }
  return VERDICT_LEGAL;
}

// Judges a placement whose tiles are laid, and sets its score and equity.
static verdict_t judge_laid_placement(const Judge *judge, JudgeTurn *turn,
                                      const int *used) {
  const TurnId *id = &turn->id;
  for (int ml = 0; ml < judge->ld_size; ml++) {
    if (used[ml] > judge->position.rack[ml]) {
      return VERDICT_NOT_IN_RACK;
    }
  }
  if (judge->is_opening && judge->opening_is_symmetric &&
      id->dir == BOARD_VERTICAL_DIRECTION) {
    return VERDICT_LISTED_THE_OTHER_WAY;
  }
  const int row_step = id->dir == BOARD_VERTICAL_DIRECTION ? 1 : 0;
  const int col_step = 1 - row_step;
  MachineLetter letters[BOARD_DIM];
  Equity score;
  int length = read_word(judge, id->row, id->col, id->dir, letters, &score);
  assert(length == id->length);
  if (!is_judge_word(judge->words, judge->words_are_in_any_order, letters,
                     length)) {
    return VERDICT_NOT_A_WORD;
  }
  bool is_connected = id->num_tiles < id->length;
  Equity adjustment = 0;
  for (int offset = 0; offset < id->length; offset++) {
    if (id->tiles[offset] == 0) {
      continue;
    }
    const int row = id->row + offset * row_step;
    const int col = id->col + offset * col_step;
    Equity cross_score;
    length = read_word(judge, row, col, 1 - id->dir, letters, &cross_score);
    if (length > 1) {
      if (!is_judge_word(judge->words, judge->words_are_in_any_order, letters,
                         length)) {
        return VERDICT_NOT_A_WORD;
      }
      // One tile that makes a word both ways is one play, not two.
      if (id->num_tiles == 1 && id->dir == BOARD_VERTICAL_DIRECTION) {
        return VERDICT_LISTED_THE_OTHER_WAY;
      }
      score += cross_score;
      is_connected = true;
    }
    if (judge->is_opening) {
      if (row == judge->start_row && col == judge->start_col) {
        is_connected = true;
      }
      if (judge->sorts_by_equity &&
          ld_get_is_vowel(judge->ld,
                          get_unblanked_machine_letter(id->tiles[offset]))) {
        adjustment += get_opening_penalty(judge, row, col, id->dir);
      }
    }
  }
  if (!is_connected) {
    return VERDICT_DISCONNECTED;
  }
  if (id->num_tiles == RACK_SIZE) {
    score += judge->bingo_bonus;
  }
  turn->score = score;
  turn->equity = score;
  if (judge->sorts_by_equity) {
    turn->equity += adjustment + get_leave_equity(judge, used, false);
  }
  if (id->flipped_tile != 0 && score < int_to_equity(JUDGE_MIN_FLIP_SCORE)) {
    return VERDICT_SHORT_FLIP;
  }
  return VERDICT_LEGAL;
}

static verdict_t judge_placement(Judge *judge, JudgeTurn *turn) {
  int used[MACHINE_LETTER_MAX_VALUE] = {0};
  verdict_t verdict = lay_tiles(judge, &turn->id, used);
  if (verdict == VERDICT_LEGAL) {
    verdict = judge_laid_placement(judge, turn, used);
  }
  const int row_step = turn->id.dir == BOARD_VERTICAL_DIRECTION ? 1 : 0;
  for (int offset = 0; offset < turn->id.length; offset++) {
    const int row = turn->id.row + offset * row_step;
    const int col = turn->id.col + offset * (1 - row_step);
    if (is_open_square(judge, row, col)) {
      judge->placed[row][col] = 0;
    }
  }
  return verdict;
}

// Exchanges need a full rack of tiles in the bag, once the opponent's is full.
static bool can_exchange(const Judge *judge) {
  return judge->bag_count + judge->opp_rack_count >= 2 * RACK_SIZE;
}

// Judges the turn after its swap, which has been made, and sets its score and
// equity.
static verdict_t judge_after_swap(Judge *judge, JudgeTurn *turn) {
  turn->score = 0;
  switch (turn->id.type) {
  case GAME_EVENT_TILE_PLACEMENT_MOVE:
    return judge_placement(judge, turn);
  case GAME_EVENT_PASS:
    turn->equity = EQUITY_PASS_VALUE;
    return VERDICT_LEGAL;
  default:
    break;
  }
  assert(turn->id.type == GAME_EVENT_EXCHANGE);
  if (!can_exchange(judge)) {
    return VERDICT_NO_EXCHANGE;
  }
  if (turn->id.num_tiles == 0 || turn->id.num_tiles > RACK_SIZE ||
      turn->id.num_tiles != turn->id.length) {
    return VERDICT_BAD_SHAPE;
  }
  int used[MACHINE_LETTER_MAX_VALUE] = {0};
  for (int tile_idx = 0; tile_idx < turn->id.num_tiles; tile_idx++) {
    const MachineLetter ml = turn->id.tiles[tile_idx];
    if (ml >= judge->ld_size || ++used[ml] > judge->position.rack[ml]) {
      return VERDICT_NOT_IN_RACK;
    }
  }
  turn->equity =
      judge->sorts_by_equity ? get_leave_equity(judge, used, true) : 0;
  return VERDICT_LEGAL;
}

// Makes the position the one after a swap at (row, col), or the start for a row
// of -1. Returns whether there is such a swap.
static bool make_judge_swap(Judge *judge, int row, int col) {
  judge->position = judge->start;
  judge->swap = (TurnId){0};
  if (row < 0) {
    return true;
  }
  JudgeSquare *square = &judge->position.squares[row][col];
  const MachineLetter given = get_unblanked_machine_letter(square->letter);
  const MachineLetter taken = square->tile_under;
  if (taken == 0 || judge->position.rack[given] == 0) {
    return false;
  }
  judge->position.rack[given]--;
  judge->position.rack[taken]++;
  square->letter = given;
  square->tile_under = 0;
  judge->swap.swap_row = (uint8_t)row;
  judge->swap.swap_col = (uint8_t)col;
  judge->swap.swap_given = given;
  judge->swap.swap_taken = taken;
  return true;
}

// Judges a turn that someone else says is legal.
static verdict_t judge_turn(Judge *judge, JudgeTurn *turn) {
  const TurnId *id = &turn->id;
  if (id->swap_taken == 0) {
    (void)make_judge_swap(judge, -1, 0);
  } else if (!is_open_square(judge, id->swap_row, id->swap_col) ||
             !make_judge_swap(judge, id->swap_row, id->swap_col) ||
             judge->swap.swap_given != id->swap_given ||
             judge->swap.swap_taken != id->swap_taken) {
    return VERDICT_BAD_SWAP;
  }
  return judge_after_swap(judge, turn);
}

static void load_position(Judge *judge, const Game *game,
                          move_sort_t sort_type) {
  const Board *board = game_get_board(game);
  assert(!board_get_transposed(board));
  const int player_idx = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, player_idx);
  const Rack *rack = player_get_rack(player);
  const Rack *opp_rack = player_get_rack(game_get_player(game, 1 - player_idx));
  // Each would add something to the equities.
  assert(player_get_pat(player) == NULL);
  assert(player_get_peg_adjust(player) == NULL);
  assert(player_get_pool_shift_table(player) == NULL);
  judge->game = game;
  judge->words = judge->words_by_player[player_idx];
  judge->ld = game_get_ld(game);
  judge->ld_size = ld_get_size(judge->ld);
  assert(judge->ld_size <= JUDGE_FLIP_BIT);
  judge->klv = player_get_klv(player);
  judge->sorts_by_equity = sort_type == MOVE_SORT_EQUITY;
  judge->start_row = board_get_start_coord(board, 0);
  judge->start_col = board_get_start_coord(board, 1);
  judge->bag_count = bag_get_letters(game_get_bag(game));
  judge->bingo_bonus = game_get_bingo_bonus(game);
  judge->rack_total = 0;
  judge->opp_rack_count = 0;
  judge->opp_rack_score = 0;
  memset(judge->start.rack, 0, sizeof(judge->start.rack));
  for (int ml = 0; ml < judge->ld_size; ml++) {
    judge->start.rack[ml] = rack_get_letter(rack, (MachineLetter)ml);
    judge->rack_total += judge->start.rack[ml];
    const int opp_count = rack_get_letter(opp_rack, (MachineLetter)ml);
    judge->opp_rack_count += opp_count;
    judge->opp_rack_score +=
        opp_count * ld_get_score(judge->ld, (MachineLetter)ml);
  }
  assert(judge->rack_total <= RACK_SIZE);
  judge->is_opening = true;
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      const BonusSquare bonus_square = board_get_bonus_square(board, row, col);
      JudgeSquare *square = &judge->start.squares[row][col];
      *square = (JudgeSquare){.is_brick = bonus_square_is_brick(bonus_square)};
      if (square->is_brick) {
        continue;
      }
      square->letter_multiplier =
          (int8_t)bonus_square_get_letter_multiplier(bonus_square);
      square->word_multiplier =
          (int8_t)bonus_square_get_word_multiplier(bonus_square);
      square->letter = board_get_letter(board, row, col);
      square->tile_under = board_get_tile_under_fake_blank(board, row, col);
      assert(square->tile_under == 0 || get_is_blanked(square->letter));
      if (square->letter != 0) {
        judge->is_opening = false;
      }
    }
  }
  // Then the plays down are the plays across with the board turned over, and
  // the generator leaves them out.
  judge->opening_is_symmetric = judge->start_row == judge->start_col;
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      const JudgeSquare *square = &judge->start.squares[row][col];
      const JudgeSquare *mirror = &judge->start.squares[col][row];
      if (square->is_brick != mirror->is_brick ||
          square->letter_multiplier != mirror->letter_multiplier ||
          square->word_multiplier != mirror->word_multiplier) {
        judge->opening_is_symmetric = false;
      }
    }
  }
  (void)make_judge_swap(judge, -1, 0);
}

// ---------------------------------------------------------------------------
// The search

// 1 if the first is the better turn, 0 if the second is, and -1 if they are the
// same turn, by the generator's order of moves.
static int compare_turns_by_value(const JudgeTurn *first,
                                  const JudgeTurn *second) {
  if (first->equity != second->equity) {
    return first->equity > second->equity;
  }
  if (first->score != second->score) {
    return first->score > second->score;
  }
  Move first_move;
  Move second_move;
  turn_to_move(first, &first_move);
  turn_to_move(second, &second_move);
  return compare_moves(&first_move, &second_move, true);
}

static void record_turn(Judge *judge, const JudgeTurn *turn) {
  judge->num_turns++;
  if (judge->num_turns == 1 ||
      compare_turns_by_value(turn, &judge->best) == 1) {
    judge->best = *turn;
  }
  if (judge->keeps_turns && judge->turns.count < JUDGE_MAX_LISTED) {
    add_to_list(&judge->turns, turn);
  }
}

// Records a placement found, which must be a legal play but that a flip can
// score too little. With a flip, there is one for each tile that can be the one
// upside down: turn has the first of these. Returns whether it is recorded.
static bool record_placement(Judge *judge, JudgeTurn *turn) {
  verdict_t verdict = judge_placement(judge, turn);
  if (verdict == VERDICT_SHORT_FLIP) {
    if (turn->score == int_to_equity(JUDGE_MIN_FLIP_SCORE - 1)) {
      judge->num_flips_of_49++;
    }
    return false;
  }
  assert(verdict == VERDICT_LEGAL);
  record_turn(judge, turn);
  if (!turn_has_flip(turn)) {
    return true;
  }
  int num_flips = 1;
  for (int ml = turn->id.flipped_tile + 1; ml < judge->ld_size; ml++) {
    int num_left = judge->position.rack[ml];
    for (int offset = 0; offset < turn->id.length; offset++) {
      num_left -= turn->id.tiles[offset] == ml ? 1 : 0;
    }
    if (num_left > 0) {
      JudgeTurn other_flip = *turn;
      other_flip.id.flipped_tile = (uint8_t)ml;
      verdict = judge_placement(judge, &other_flip);
      assert(verdict == VERDICT_LEGAL && other_flip.score == turn->score);
      record_turn(judge, &other_flip);
      num_flips++;
    }
  }
  judge->num_flips += num_flips;
  if (turn->score == int_to_equity(JUDGE_MIN_FLIP_SCORE)) {
    judge->num_flips_of_exactly_50 += num_flips;
  }
  return true;
}

// The first tile that can be the flipped one with these tiles face up, or 0.
static MachineLetter get_first_flip(const Judge *judge,
                                    const MachineLetter *tiles, int length) {
  for (int ml = 1; ml < judge->ld_size; ml++) {
    int num_left = judge->position.rack[ml];
    for (int tile_idx = 0; tile_idx < length; tile_idx++) {
      num_left -= tiles[tile_idx] == ml ? 1 : 0;
    }
    if (num_left > 0) {
      return (MachineLetter)ml;
    }
  }
  return 0;
}

// Sets the letters that can go on each empty square for the word across a play
// in each direction.
static void set_allowed_letters(Judge *judge) {
  for (int dir = 0; dir < 2; dir++) {
    for (int row = 0; row < BOARD_DIM; row++) {
      for (int col = 0; col < BOARD_DIM; col++) {
        uint64_t *allowed = &judge->allowed_letters[dir][row][col];
        *allowed = 0;
        if (!is_open_square(judge, row, col) ||
            get_letter(judge, row, col) != 0) {
          continue;
        }
        for (int ml = 1; ml < judge->ld_size; ml++) {
          MachineLetter letters[BOARD_DIM];
          Equity score;
          judge->placed[row][col] = (MachineLetter)ml;
          const int length =
              read_word(judge, row, col, 1 - dir, letters, &score);
          if (length < 2 ||
              is_judge_word(judge->words, judge->words_are_in_any_order,
                            letters, length)) {
            *allowed |= UINT64_C(1) << ml;
          }
        }
        judge->placed[row][col] = 0;
      }
    }
  }
}

static bool has_neighbor_across(const Judge *judge, int row, int col, int dir) {
  const int row_step = dir == BOARD_VERTICAL_DIRECTION ? 0 : 1;
  const int col_step = 1 - row_step;
  return get_letter(judge, row - row_step, col - col_step) != 0 ||
         get_letter(judge, row + row_step, col + col_step) != 0;
}

// Whether a tile on the square connects a play in this direction to the board.
static bool connects(const Judge *judge, int row, int col, int dir) {
  return has_neighbor_across(judge, row, col, dir) ||
         (judge->is_opening && row == judge->start_row &&
          col == judge->start_col);
}

// Sets the placements whose words start at a square: a word starts after an
// edge or an empty square, and ends before one.
static void add_placements_from(Judge *judge, int row, int col, int dir) {
  const int row_step = dir == BOARD_VERTICAL_DIRECTION ? 1 : 0;
  const int col_step = 1 - row_step;
  if (get_letter(judge, row - row_step, col - col_step) != 0) {
    return;
  }
  JudgePlacement placement = {
      .dir = (uint8_t)dir, .row = (uint8_t)row, .col = (uint8_t)col};
  bool is_connected = false;
  while (true) {
    const int next_row = row + placement.length * row_step;
    const int next_col = col + placement.length * col_step;
    if (!is_open_square(judge, next_row, next_col)) {
      return;
    }
    const MachineLetter letter = get_letter(judge, next_row, next_col);
    if (letter != 0) {
      insert_in_order(placement.through, placement.num_through,
                      get_unblanked_machine_letter(letter));
      placement.num_through++;
      is_connected = true;
    } else {
      if (placement.num_tiles == judge->rack_total) {
        return;
      }
      placement.offsets[placement.num_tiles++] = placement.length;
      is_connected = is_connected || connects(judge, next_row, next_col, dir);
    }
    placement.length++;
    if (placement.length < 2 || placement.num_tiles == 0 || !is_connected ||
        get_letter(judge, next_row + row_step, next_col + col_step) != 0) {
      continue;
    }
    // One tile that makes a word both ways is one play, not two.
    if (dir == BOARD_VERTICAL_DIRECTION && placement.num_tiles == 1 &&
        has_neighbor_across(judge, row + placement.offsets[0], col, dir)) {
      continue;
    }
    judge->placements[judge->num_placements++] = placement;
  }
}

static int compare_placements(const void *left, const void *right) {
  const JudgePlacement *first = (const JudgePlacement *)left;
  const JudgePlacement *second = (const JudgePlacement *)right;
  if (first->num_tiles != second->num_tiles) {
    return first->num_tiles - second->num_tiles;
  }
  if (first->num_through != second->num_through) {
    return first->num_through - second->num_through;
  }
  return memcmp(first->through, second->through, first->num_through);
}

static void set_placements(Judge *judge) {
  judge->num_placements = 0;
  const int num_dirs = judge->is_opening && judge->opening_is_symmetric ? 1 : 2;
  for (int dir = 0; dir < num_dirs; dir++) {
    for (int row = 0; row < BOARD_DIM; row++) {
      for (int col = 0; col < BOARD_DIM; col++) {
        if (is_open_square(judge, row, col)) {
          add_placements_from(judge, row, col, dir);
        }
      }
    }
  }
}

// The words that are spelled: lays the tiles of a placement one by one, along
// the words that go on from the letters so far.
typedef struct SpelledSearch {
  Judge *judge;
  const JudgePlacement *placement;
  int rack[MACHINE_LETTER_MAX_VALUE];
  JudgeTurn turn;
  bool has_flip;
} SpelledSearch;

static void search_spelled(SpelledSearch *search, int offset, int node_idx) {
  Judge *judge = search->judge;
  const JudgePlacement *placement = search->placement;
  TurnId *id = &search->turn.id;
  if (offset == placement->length) {
    if (!judge->words->nodes[node_idx].ends_word) {
      return;
    }
    JudgeTurn turn = search->turn;
    if (search->has_flip) {
      turn.id.flipped_tile = get_first_flip(judge, id->tiles, id->length);
      if (turn.id.flipped_tile == 0) {
        return;
      }
    }
    (void)record_placement(judge, &turn);
    return;
  }
  const bool is_vertical = placement->dir == BOARD_VERTICAL_DIRECTION;
  const int row = placement->row + (is_vertical ? offset : 0);
  const int col = placement->col + (is_vertical ? 0 : offset);
  const MachineLetter through = judge->position.squares[row][col].letter;
  if (through != 0) {
    const int child_idx = find_child(judge->words, node_idx,
                                     get_unblanked_machine_letter(through));
    if (child_idx != 0) {
      search_spelled(search, offset + 1, child_idx);
    }
    return;
  }
  const uint64_t allowed = judge->allowed_letters[placement->dir][row][col];
  for (int child_idx = judge->words->nodes[node_idx].first_child;
       child_idx != 0;
       child_idx = judge->words->nodes[child_idx].next_sibling) {
    const MachineLetter letter = judge->words->nodes[child_idx].letter;
    if ((allowed & (UINT64_C(1) << letter)) == 0) {
      continue;
    }
    if (search->rack[letter] > 0) {
      search->rack[letter]--;
      id->tiles[offset] = letter;
      search_spelled(search, offset + 1, child_idx);
      search->rack[letter]++;
    }
    id->tiles[offset] = get_blanked_machine_letter(letter);
    if (search->rack[BLANK_MACHINE_LETTER] > 0) {
      search->rack[BLANK_MACHINE_LETTER]--;
      search_spelled(search, offset + 1, child_idx);
      search->rack[BLANK_MACHINE_LETTER]++;
    }
    if (judge->allows_flips && !search->has_flip) {
      search->has_flip = true;
      id->flipped_index = (uint8_t)offset;
      search_spelled(search, offset + 1, child_idx);
      id->flipped_index = 0;
      search->has_flip = false;
    }
    id->tiles[offset] = 0;
  }
}

static TurnId make_placement_id(const Judge *judge,
                                const JudgePlacement *placement) {
  TurnId id = judge->swap;
  id.type = GAME_EVENT_TILE_PLACEMENT_MOVE;
  id.dir = placement->dir;
  id.row = placement->row;
  id.col = placement->col;
  id.length = placement->length;
  id.num_tiles = placement->num_tiles;
  return id;
}

static void add_spelled_plays(Judge *judge) {
  for (int placement_idx = 0; placement_idx < judge->num_placements;
       placement_idx++) {
    const JudgePlacement *placement = &judge->placements[placement_idx];
    SpelledSearch search = {.judge = judge, .placement = placement};
    memcpy(search.rack, judge->position.rack, sizeof(search.rack));
    search.turn.id = make_placement_id(judge, placement);
    search_spelled(&search, 0, 0);
  }
}

// The words in any order: finds the sets of tiles that make a word with the
// letters played through, and then the orders of each.
typedef struct TileChoice {
  const JudgePlacement *placement;
  MachineLetter naturals[RACK_SIZE];
  int num_naturals;
  // Of the blanks and the flipped tile, sorted.
  MachineLetter blank_letters[RACK_SIZE];
  int num_blanks;
} TileChoice;

static void add_tile_choice(Judge *judge, const TileChoice *choice,
                            MachineLetter flipped_letter) {
  if (judge->num_tile_choices == judge->tile_choices_capacity) {
    judge->tile_choices_capacity = judge->tile_choices_capacity * 2 + 1024;
    judge->tile_choices = realloc_or_die(
        judge->tile_choices,
        sizeof(JudgeTiles) * (size_t)judge->tile_choices_capacity);
  }
  JudgeTiles *added = &judge->tile_choices[judge->num_tile_choices++];
  *added = (JudgeTiles){0};
  int num_tiles = 0;
  for (; num_tiles < choice->num_naturals; num_tiles++) {
    added->tiles[num_tiles] = choice->naturals[num_tiles];
  }
  bool needs_flip = flipped_letter != 0;
  for (int blank_idx = 0; blank_idx < choice->num_blanks; blank_idx++) {
    MachineLetter tile =
        get_blanked_machine_letter(choice->blank_letters[blank_idx]);
    if (needs_flip && choice->blank_letters[blank_idx] == flipped_letter) {
      tile |= JUDGE_FLIP_BIT;
      needs_flip = false;
    }
    insert_in_order(added->tiles, num_tiles, tile);
    num_tiles++;
  }
}

static void choose_blank_letters(Judge *judge, TileChoice *choice,
                                 int blank_idx, int min_ml) {
  if (blank_idx < choice->num_blanks) {
    for (int ml = min_ml; ml < judge->ld_size; ml++) {
      choice->blank_letters[blank_idx] = (MachineLetter)ml;
      choose_blank_letters(judge, choice, blank_idx + 1, ml);
    }
    return;
  }
  MachineLetter letters[BOARD_DIM];
  int length = choice->placement->num_through;
  memcpy(letters, choice->placement->through, sizeof(letters));
  for (int tile_idx = 0; tile_idx < choice->num_naturals; tile_idx++) {
    insert_in_order(letters, length++, choice->naturals[tile_idx]);
  }
  for (int tile_idx = 0; tile_idx < choice->num_blanks; tile_idx++) {
    insert_in_order(letters, length++, choice->blank_letters[tile_idx]);
  }
  if (!has_sorted_letters(judge->words, letters, length)) {
    return;
  }
  const int num_real_blanks = judge->position.rack[BLANK_MACHINE_LETTER];
  if (choice->num_blanks <= num_real_blanks) {
    add_tile_choice(judge, choice, 0);
  }
  if (!judge->allows_flips || choice->num_blanks == 0 ||
      choice->num_blanks - 1 > num_real_blanks ||
      get_first_flip(judge, choice->naturals, choice->num_naturals) == 0) {
    return;
  }
  for (int tile_idx = 0; tile_idx < choice->num_blanks; tile_idx++) {
    const MachineLetter letter = choice->blank_letters[tile_idx];
    if (tile_idx == 0 || choice->blank_letters[tile_idx - 1] != letter) {
      add_tile_choice(judge, choice, letter);
    }
  }
}

static void choose_naturals(Judge *judge, TileChoice *choice, int ml) {
  const int num_tiles = choice->placement->num_tiles;
  if (ml == judge->ld_size) {
    choice->num_blanks = num_tiles - choice->num_naturals;
    if (choice->num_blanks <= judge->position.rack[BLANK_MACHINE_LETTER] + 1) {
      choose_blank_letters(judge, choice, 0, 1);
    }
    return;
  }
  const int num_naturals = choice->num_naturals;
  choose_naturals(judge, choice, ml + 1);
  for (int count = 1;
       count <= judge->position.rack[ml] && num_naturals + count <= num_tiles;
       count++) {
    choice->naturals[num_naturals + count - 1] = (MachineLetter)ml;
    choice->num_naturals = num_naturals + count;
    choose_naturals(judge, choice, ml + 1);
  }
  choice->num_naturals = num_naturals;
}

static void put_tile(TurnId *id, int offset, MachineLetter tile) {
  if (get_is_blanked(tile) && (tile & JUDGE_FLIP_BIT) != 0) {
    id->flipped_index = (uint8_t)offset;
    tile = (MachineLetter)(tile & ~JUDGE_FLIP_BIT);
  }
  id->tiles[offset] = tile;
}

static void clear_flip_index(TurnId *id, MachineLetter tile) {
  if (get_is_blanked(tile) && (tile & JUDGE_FLIP_BIT) != 0) {
    id->flipped_index = 0;
  }
}

static bool square_allows_tile(const Judge *judge,
                               const JudgePlacement *placement, int square_idx,
                               MachineLetter tile) {
  MachineLetter letter = get_unblanked_machine_letter(tile);
  if (get_is_blanked(tile)) {
    letter = (MachineLetter)(letter & ~JUDGE_FLIP_BIT);
  }
  const int offset = placement->offsets[square_idx];
  const bool is_vertical = placement->dir == BOARD_VERTICAL_DIRECTION;
  const uint64_t allowed =
      judge->allowed_letters[placement->dir]
                            [placement->row + (is_vertical ? offset : 0)]
                            [placement->col + (is_vertical ? 0 : offset)];
  return (allowed & (UINT64_C(1) << letter)) != 0;
}

// Goes through the orders of the tiles that the words across allow. Records
// every one, or with a best turn, keeps the best that is legal in it.
static void order_tiles(Judge *judge, const JudgePlacement *placement,
                        const MachineLetter *tiles, int square_idx,
                        int used_tiles, JudgeTurn *turn, JudgeTurn *best) {
  if (square_idx == placement->num_tiles) {
    if (best == NULL) {
      JudgeTurn recorded = *turn;
      (void)record_placement(judge, &recorded);
    } else if (judge_placement(judge, turn) == VERDICT_LEGAL &&
               (best->id.num_tiles == 0 ||
                compare_turns_by_value(turn, best) == 1)) {
      *best = *turn;
    }
    return;
  }
  int last_tile = -1;
  for (int tile_idx = 0; tile_idx < placement->num_tiles; tile_idx++) {
    if ((used_tiles & (1 << tile_idx)) != 0 || tiles[tile_idx] == last_tile) {
      continue;
    }
    last_tile = tiles[tile_idx];
    if (!square_allows_tile(judge, placement, square_idx, tiles[tile_idx])) {
      continue;
    }
    const int offset = placement->offsets[square_idx];
    put_tile(&turn->id, offset, tiles[tile_idx]);
    order_tiles(judge, placement, tiles, square_idx + 1,
                used_tiles | (1 << tile_idx), turn, best);
    clear_flip_index(&turn->id, tiles[tile_idx]);
  }
}

// Sets the order of the tiles that has the most equity, or the highest score,
// if any order is allowed. What a tile adds depends only on its square, so the
// best way to fill the last squares with some tiles is found once.
static bool find_best_order(const Judge *judge, const JudgePlacement *placement,
                            const MachineLetter *tiles, bool by_score,
                            TurnId *id) {
  const int num_tiles = placement->num_tiles;
  const bool is_vertical = placement->dir == BOARD_VERTICAL_DIRECTION;
  int word_multiplier = 1;
  const JudgeSquare *squares[RACK_SIZE];
  for (int square_idx = 0; square_idx < num_tiles; square_idx++) {
    const int offset = placement->offsets[square_idx];
    squares[square_idx] =
        &judge->position.squares[placement->row + (is_vertical ? offset : 0)]
                                [placement->col + (is_vertical ? 0 : offset)];
    word_multiplier *= squares[square_idx]->word_multiplier;
  }
  int64_t tile_values[RACK_SIZE][RACK_SIZE];
  for (int square_idx = 0; square_idx < num_tiles; square_idx++) {
    const JudgeSquare *square = squares[square_idx];
    const int offset = placement->offsets[square_idx];
    const int row = placement->row + (is_vertical ? offset : 0);
    const int col = placement->col + (is_vertical ? 0 : offset);
    int multiplier = word_multiplier;
    if (has_neighbor_across(judge, row, col, placement->dir)) {
      multiplier += square->word_multiplier;
    }
    multiplier *= square->letter_multiplier;
    for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
      const MachineLetter tile = tiles[tile_idx];
      if (!square_allows_tile(judge, placement, square_idx, tile)) {
        tile_values[square_idx][tile_idx] = JUDGE_INFEASIBLE;
        continue;
      }
      const int64_t score = (int64_t)get_tile_score(judge, tile) * multiplier;
      int64_t equity = score;
      const MachineLetter letter =
          get_is_blanked(tile)
              ? (MachineLetter)(get_unblanked_machine_letter(tile) &
                                ~JUDGE_FLIP_BIT)
              : tile;
      if (judge->is_opening && judge->sorts_by_equity &&
          ld_get_is_vowel(judge->ld, letter)) {
        equity += get_opening_penalty(judge, row, col, placement->dir);
      }
      tile_values[square_idx][tile_idx] =
          by_score ? score * JUDGE_VALUE_UNIT + equity
                   : equity * JUDGE_VALUE_UNIT + score;
    }
  }
  int64_t values[JUDGE_NUM_TILE_SETS];
  uint8_t first_tiles[JUDGE_NUM_TILE_SETS];
  int8_t num_in_set[JUDGE_NUM_TILE_SETS];
  values[0] = 0;
  num_in_set[0] = 0;
  const int all_tiles = (1 << num_tiles) - 1;
  for (int tile_set = 1; tile_set <= all_tiles; tile_set++) {
    values[tile_set] = JUDGE_INFEASIBLE;
    first_tiles[tile_set] = 0;
    num_in_set[tile_set] = (int8_t)(num_in_set[tile_set / 2] + (tile_set & 1));
    const int square_idx = num_tiles - num_in_set[tile_set];
    for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
      const int rest = tile_set & ~(1 << tile_idx);
      if (rest == tile_set || values[rest] == JUDGE_INFEASIBLE ||
          tile_values[square_idx][tile_idx] == JUDGE_INFEASIBLE) {
        continue;
      }
      const int64_t value = values[rest] + tile_values[square_idx][tile_idx];
      // Of equals, the smallest first tile, as the tiles are sorted.
      if (values[tile_set] == JUDGE_INFEASIBLE || value > values[tile_set]) {
        values[tile_set] = value;
        first_tiles[tile_set] = (uint8_t)tile_idx;
      }
    }
  }
  if (values[all_tiles] == JUDGE_INFEASIBLE) {
    return false;
  }
  int tile_set = all_tiles;
  for (int square_idx = 0; square_idx < num_tiles; square_idx++) {
    const int tile_idx = first_tiles[tile_set];
    put_tile(id, placement->offsets[square_idx], tiles[tile_idx]);
    tile_set &= ~(1 << tile_idx);
  }
  return true;
}

// Records the best order of the tiles that is a legal play.
static void add_best_order(Judge *judge, const JudgePlacement *placement,
                           const MachineLetter *tiles, const JudgeTurn *turn) {
  JudgeTurn best = *turn;
  if (!find_best_order(judge, placement, tiles, false, &best.id)) {
    return;
  }
  if (record_placement(judge, &best) || !judge->is_opening) {
    // Only for the first play is the best order not always the highest score,
    // so another can't have enough for a flip.
    return;
  }
  best = *turn;
  (void)find_best_order(judge, placement, tiles, true, &best.id);
  if (judge_placement(judge, &best) != VERDICT_LEGAL) {
    return;
  }
  JudgeTurn ordered = *turn;
  best = (JudgeTurn){0};
  order_tiles(judge, placement, tiles, 0, 0, &ordered, &best);
  assert(best.id.num_tiles > 0);
  const bool is_recorded = record_placement(judge, &best);
  assert(is_recorded);
}

static void add_plays_in_any_order(Judge *judge) {
  qsort(judge->placements, (size_t)judge->num_placements,
        sizeof(JudgePlacement), compare_placements);
  for (int placement_idx = 0; placement_idx < judge->num_placements;
       placement_idx++) {
    const JudgePlacement *placement = &judge->placements[placement_idx];
    if (placement_idx == 0 || compare_placements(placement - 1, placement)) {
      judge->num_tile_choices = 0;
      TileChoice choice = {.placement = placement};
      choose_naturals(judge, &choice, 1);
    }
    for (int choice_idx = 0; choice_idx < judge->num_tile_choices;
         choice_idx++) {
      const MachineLetter *tiles = judge->tile_choices[choice_idx].tiles;
      JudgeTurn turn = {.id = make_placement_id(judge, placement)};
      MachineLetter face_up[RACK_SIZE] = {0};
      bool has_flip = false;
      for (int tile_idx = 0; tile_idx < placement->num_tiles; tile_idx++) {
        face_up[tile_idx] = tiles[tile_idx];
        has_flip = has_flip || (get_is_blanked(tiles[tile_idx]) &&
                                (tiles[tile_idx] & JUDGE_FLIP_BIT) != 0);
      }
      if (has_flip) {
        turn.id.flipped_tile =
            get_first_flip(judge, face_up, placement->num_tiles);
      }
      if (judge->lists_every_order) {
        order_tiles(judge, placement, tiles, 0, 0, &turn, NULL);
      } else {
        add_best_order(judge, placement, tiles, &turn);
      }
    }
  }
}

static void add_exchanges(Judge *judge, JudgeTurn *turn, int ml) {
  if (ml == judge->ld_size) {
    if (turn->id.num_tiles > 0) {
      const verdict_t verdict = judge_after_swap(judge, turn);
      assert(verdict == VERDICT_LEGAL);
      record_turn(judge, turn);
    }
    return;
  }
  const uint8_t num_tiles = turn->id.num_tiles;
  for (int count = 0; count <= judge->position.rack[ml]; count++) {
    if (count > 0) {
      turn->id.tiles[turn->id.num_tiles++] = (MachineLetter)ml;
      turn->id.length++;
    }
    add_exchanges(judge, turn, ml + 1);
  }
  for (int tile_idx = num_tiles; tile_idx < turn->id.num_tiles; tile_idx++) {
    turn->id.tiles[tile_idx] = 0;
  }
  turn->id.num_tiles = num_tiles;
  turn->id.length = num_tiles;
}

// Finds every turn of the position: the best, and with keeps_turns all of them.
static void find_turns(Judge *judge, const Game *game, move_sort_t sort_type,
                       bool keeps_turns) {
  load_position(judge, game, sort_type);
  judge->keeps_turns = keeps_turns;
  judge->turns.count = 0;
  judge->num_turns = 0;
  judge->num_flips = 0;
  judge->num_flips_of_49 = 0;
  judge->num_flips_of_exactly_50 = 0;
  // A swap changes no letter, so the words that can be made stay the same.
  set_allowed_letters(judge);
  set_placements(judge);
  for (int square_idx = -1; square_idx < BOARD_DIM * BOARD_DIM; square_idx++) {
    if (!make_judge_swap(judge, square_idx < 0 ? -1 : square_idx / BOARD_DIM,
                         square_idx < 0 ? 0 : square_idx % BOARD_DIM)) {
      continue;
    }
    JudgeTurn turn = {.id = judge->swap};
    turn.id.type = GAME_EVENT_PASS;
    (void)judge_after_swap(judge, &turn);
    record_turn(judge, &turn);
    if (can_exchange(judge)) {
      turn.id.type = GAME_EVENT_EXCHANGE;
      add_exchanges(judge, &turn, 0);
    }
    if (judge->words_are_in_any_order) {
      add_plays_in_any_order(judge);
    } else {
      add_spelled_plays(judge);
    }
  }
}

static Judge *create_judge(const char *data_paths, const char *lexica,
                           bool allows_flips, bool words_are_in_any_order,
                           bool lists_every_order) {
  Judge *judge = calloc_or_die(1, sizeof(Judge));
  judge->allows_flips = allows_flips;
  judge->words_are_in_any_order = words_are_in_any_order;
  judge->lists_every_order = lists_every_order;
  StringSplitter *names = split_string(lexica, '+', true);
  const int num_names = string_splitter_get_number_of_items(names);
  assert(num_names == 1 || num_names == 2);
  for (int player_idx = 0; player_idx < num_names; player_idx++) {
    judge->words_by_player[player_idx] =
        create_words(data_paths, string_splitter_get_item(names, player_idx),
                     words_are_in_any_order);
  }
  if (num_names == 1) {
    judge->words_by_player[1] = judge->words_by_player[0];
  }
  string_splitter_destroy(names);
  judge->placements = malloc_or_die(sizeof(JudgePlacement) * 2 * BOARD_DIM *
                                    BOARD_DIM * BOARD_DIM);
  return judge;
}

static void destroy_judge(Judge *judge) {
  if (judge->words_by_player[1] != judge->words_by_player[0]) {
    destroy_words(judge->words_by_player[1]);
  }
  destroy_words(judge->words_by_player[0]);
  free(judge->placements);
  free(judge->tile_choices);
  free(judge->turns.turns);
  free(judge);
}

// ---------------------------------------------------------------------------
// The comparison

// What a list has one turn for, the best. For words in any order from a
// wordmap that is a set of tiles, and how it tells sets with blanks apart is up
// to the generator.
typedef enum {
  // Every turn is there.
  CLASS_TURN,
  // Tiles face up, the letters of real blanks, that of the flip, and its tile.
  CLASS_TILES,
  // The same, but not which of the blanks is the flip.
  CLASS_BLANK_LETTERS,
  // The same as CLASS_TILES, but not the letters of real blanks.
  CLASS_FLIPPED_LETTER,
  // Which tiles leave the rack, and which of them is the flip. For each of
  // these there is a turn for each of the blanks being the flip: only their
  // letters are the best ones.
  CLASS_FLIPPED_BLANK,
  // The same, with one of the blanks as the flip.
  CLASS_RACK_TILES,
  NUM_CLASSES,
} turn_class_t;

static const char *const class_names[] = {
    "turn",           "tiles",         "blank letters",
    "flipped letter", "flipped blank", "rack tiles",
};

// How often something was wrong.
typedef struct FailureKind {
  char what[JUDGE_FAILURE_LENGTH];
  int count;
} FailureKind;

typedef struct JudgeStats {
  int num_positions;
  int num_best;
  int num_best_flips;
  int num_best_swaps;
  int num_best_swap_flips;
  int num_lists;
  int num_long_lists;
  int num_lists_by_class[NUM_CLASSES];
  int64_t num_compared;
  int64_t num_flips;
  int64_t num_flips_of_exactly_50;
  int64_t num_flips_of_49;
  int64_t num_swaps;
  int num_same_letter_flips;
  int max_fake_blanks;
  int num_empty_bags;
  int num_other_records;
  int num_carried;
  int num_validated;
  int num_failures;
  int num_failed_lists;
  FailureKind failure_kinds[JUDGE_MAX_FAILURE_KINDS];
  // Best turns of the right value that lose a tie by compare_moves.
  int num_ties_broken_differently;
  // For checking the comparison itself.
  bool is_quiet;
} JudgeStats;

static void add_failure(JudgeStats *stats, const Judge *judge, const char *what,
                        const JudgeTurn *generated, const JudgeTurn *expected) {
  stats->num_failures++;
  if (stats->is_quiet) {
    return;
  }
  // Kinds that don't fit are counted with the last.
  int kind_idx = 0;
  while (kind_idx < JUDGE_MAX_FAILURE_KINDS - 1 &&
         stats->failure_kinds[kind_idx].count > 0 &&
         !strings_equal(stats->failure_kinds[kind_idx].what, what)) {
    kind_idx++;
  }
  FailureKind *kind = &stats->failure_kinds[kind_idx];
  if (kind->count++ == 0) {
    (void)snprintf(kind->what, sizeof(kind->what), "%s", what);
  }
  if (kind->count > JUDGE_MAX_PRINTED) {
    return;
  }
  StringBuilder *sb = string_builder_create();
  char *cgp = game_get_cgp(judge->game, true);
  string_builder_add_formatted_string(
      sb, "FAILURE: %s\n  %s\n  player %d, %d in bag, by %s", what, cgp,
      game_get_player_on_turn_index(judge->game) + 1, judge->bag_count,
      judge->sorts_by_equity ? "equity" : "score");
  free(cgp);
  const JudgeTurn *turns[] = {generated, expected};
  const char *names[] = {"generated", "expected"};
  for (int turn_idx = 0; turn_idx < 2; turn_idx++) {
    if (turns[turn_idx] == NULL) {
      continue;
    }
    Move move;
    turn_to_move(turns[turn_idx], &move);
    string_builder_add_formatted_string(sb, "\n  %s: ", names[turn_idx]);
    string_builder_add_ucgi_move(sb, &move, game_get_board(judge->game),
                                 judge->ld);
    string_builder_add_formatted_string(sb, " (score %d, equity %d)",
                                        turns[turn_idx]->score,
                                        turns[turn_idx]->equity);
  }
  printf("%s\n", string_builder_peek(sb));
  string_builder_destroy(sb);
}

// The turn with only what its class tells apart. The tiles of a class of
// placements are a sorted set.
static TurnId get_class_id(const TurnId *id, turn_class_t turn_class) {
  TurnId class_id = *id;
  if (turn_class == CLASS_TURN || id->type != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return class_id;
  }
  memset(class_id.tiles, 0, sizeof(class_id.tiles));
  class_id.flipped_index = 0;
  int num_tiles = 0;
  int num_blanks = 0;
  for (int offset = 0; offset < id->length; offset++) {
    MachineLetter tile = id->tiles[offset];
    if (tile == 0) {
      continue;
    }
    if (get_is_blanked(tile)) {
      const bool is_flip = id->flipped_tile != 0 && offset == id->flipped_index;
      if (is_flip && turn_class == CLASS_FLIPPED_BLANK) {
        class_id.flipped_index = (uint8_t)num_blanks;
      }
      num_blanks++;
      if (turn_class == CLASS_RACK_TILES || turn_class == CLASS_FLIPPED_BLANK ||
          (turn_class == CLASS_FLIPPED_LETTER && !is_flip)) {
        tile = get_blanked_machine_letter(0);
      } else if (is_flip && turn_class != CLASS_BLANK_LETTERS) {
        tile |= JUDGE_FLIP_BIT;
      }
    }
    insert_in_order(class_id.tiles, num_tiles++, tile);
  }
  return class_id;
}

// A turn and the class that it is in.
typedef struct ClassTurn {
  TurnId class_id;
  JudgeTurn turn;
} ClassTurn;

typedef struct ClassList {
  ClassTurn *turns;
  int count;
} ClassList;

static bool are_in_same_class(const ClassTurn *first, const ClassTurn *second) {
  return memcmp(&first->class_id, &second->class_id, sizeof(TurnId)) == 0;
}

// By class, and then the best first.
static int compare_class_turns(const void *left, const void *right) {
  const ClassTurn *first = (const ClassTurn *)left;
  const ClassTurn *second = (const ClassTurn *)right;
  const int order = memcmp(&first->class_id, &second->class_id, sizeof(TurnId));
  if (order != 0) {
    return order;
  }
  if (first->turn.equity != second->turn.equity) {
    return first->turn.equity > second->turn.equity ? -1 : 1;
  }
  return (first->turn.score < second->turn.score) -
         (first->turn.score > second->turn.score);
}

static int count_blanks(const TurnId *id) {
  int num_blanks = 0;
  for (int offset = 0; offset < id->length; offset++) {
    num_blanks += get_is_blanked(id->tiles[offset]) ? 1 : 0;
  }
  return num_blanks;
}

// The turns with their classes, in order. With keeps_best_only there is one
// turn for each class, and all of the classes that the turns stand for.
static ClassList get_classes(const TurnList *list, turn_class_t turn_class,
                             bool keeps_best_only) {
  size_t capacity = 1;
  for (int turn_idx = 0; turn_idx < list->count; turn_idx++) {
    capacity += 1 + (size_t)count_blanks(&list->turns[turn_idx].id);
  }
  ClassList classes = {.turns = malloc_or_die(sizeof(ClassTurn) * capacity)};
  for (int turn_idx = 0; turn_idx < list->count; turn_idx++) {
    const JudgeTurn *turn = &list->turns[turn_idx];
    ClassTurn class_turn = {.class_id = get_class_id(&turn->id, turn_class),
                            .turn = *turn};
    if (keeps_best_only && turn_class == CLASS_FLIPPED_BLANK &&
        turn_has_flip(turn)) {
      // Another of the blanks can be the flip, for the same score.
      const int num_blanks = count_blanks(&turn->id);
      for (int blank_idx = 0; blank_idx < num_blanks; blank_idx++) {
        class_turn.class_id.flipped_index = (uint8_t)blank_idx;
        classes.turns[classes.count++] = class_turn;
      }
    } else {
      classes.turns[classes.count++] = class_turn;
    }
  }
  qsort(classes.turns, (size_t)classes.count, sizeof(ClassTurn),
        compare_class_turns);
  if (!keeps_best_only) {
    return classes;
  }
  int num_kept = 0;
  for (int turn_idx = 0; turn_idx < classes.count; turn_idx++) {
    if (num_kept == 0 || !are_in_same_class(&classes.turns[num_kept - 1],
                                            &classes.turns[turn_idx])) {
      classes.turns[num_kept++] = classes.turns[turn_idx];
    }
  }
  classes.count = num_kept;
  return classes;
}

// Compares two lists in the order of get_classes.
static void compare_classes(const Judge *judge, const ClassList *generated,
                            const ClassList *expected, JudgeStats *stats) {
  int expected_idx = 0;
  for (int turn_idx = 0; turn_idx < generated->count; turn_idx++) {
    const ClassTurn *turn = &generated->turns[turn_idx];
    if (turn_idx > 0 && are_in_same_class(turn - 1, turn)) {
      add_failure(stats, judge, "listed twice", &turn->turn, NULL);
      continue;
    }
    while (expected_idx < expected->count &&
           memcmp(&expected->turns[expected_idx].class_id, &turn->class_id,
                  sizeof(TurnId)) < 0) {
      add_failure(stats, judge, "missing", NULL,
                  &expected->turns[expected_idx].turn);
      expected_idx++;
    }
    if (expected_idx == expected->count ||
        !are_in_same_class(&expected->turns[expected_idx], turn)) {
      add_failure(stats, judge, "extra", &turn->turn, NULL);
      continue;
    }
    const JudgeTurn *expected_turn = &expected->turns[expected_idx++].turn;
    stats->num_compared++;
    if (turn->turn.score != expected_turn->score ||
        turn->turn.equity != expected_turn->equity) {
      add_failure(stats, judge, "wrong score or equity", &turn->turn,
                  expected_turn);
    }
  }
  for (; expected_idx < expected->count; expected_idx++) {
    add_failure(stats, judge, "missing", NULL,
                &expected->turns[expected_idx].turn);
  }
}

// Judges each turn of a list by itself.
static void judge_listed_turns(Judge *judge, const TurnList *generated,
                               JudgeStats *stats) {
  for (int turn_idx = 0; turn_idx < generated->count; turn_idx++) {
    const JudgeTurn *turn = &generated->turns[turn_idx];
    JudgeTurn judged = *turn;
    const verdict_t verdict = judge_turn(judge, &judged);
    if (verdict != VERDICT_LEGAL) {
      char *what = get_formatted_string("illegal: %s", verdict_names[verdict]);
      add_failure(stats, judge, what, turn, NULL);
      free(what);
    } else if (judged.score != turn->score || judged.equity != turn->equity) {
      add_failure(stats, judge, "wrong score or equity", turn, &judged);
    }
  }
}

// Compares a list of turns with every turn that the search found, which must
// have been kept. Returns what the list has a turn for.
static turn_class_t compare_lists(Judge *judge, const TurnList *generated,
                                  JudgeStats *stats) {
  judge_listed_turns(judge, generated, stats);
  turn_class_t turn_class = CLASS_TURN;
  if (judge->words_are_in_any_order && !judge->lists_every_order) {
    // The finest that fits, or else the one that does best.
    int least_failures = -1;
    for (int class_idx = CLASS_TILES;
         class_idx < NUM_CLASSES && least_failures != 0; class_idx++) {
      ClassList expected =
          get_classes(&judge->turns, (turn_class_t)class_idx, true);
      ClassList listed = get_classes(generated, (turn_class_t)class_idx, false);
      JudgeStats class_stats = {.is_quiet = true};
      compare_classes(judge, &listed, &expected, &class_stats);
      free(expected.turns);
      free(listed.turns);
      if (least_failures < 0 || class_stats.num_failures < least_failures) {
        least_failures = class_stats.num_failures;
        turn_class = (turn_class_t)class_idx;
      }
    }
  }
  ClassList expected_classes = get_classes(&judge->turns, turn_class, true);
  ClassList generated_classes = get_classes(generated, turn_class, false);
  if (turn_class == CLASS_TURN) {
    assert(expected_classes.count == judge->turns.count);
  }
  const int num_failures = stats->num_failures;
  compare_classes(judge, &generated_classes, &expected_classes, stats);
  if (stats->num_failures > num_failures && !stats->is_quiet &&
      stats->num_failed_lists++ < JUDGE_MAX_PRINTED) {
    printf("  %d turns are listed, one for each %s, and there are %d\n",
           generated->count, class_names[turn_class], expected_classes.count);
  }
  free(expected_classes.turns);
  free(generated_classes.turns);
  stats->num_lists++;
  stats->num_lists_by_class[turn_class]++;
  return turn_class;
}

// ---------------------------------------------------------------------------
// The generator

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

static void add_moves(TurnList *list, const MoveList *move_list) {
  for (int move_idx = 0; move_idx < move_list_get_count(move_list);
       move_idx++) {
    const JudgeTurn turn =
        turn_from_move(move_list_get_move(move_list, move_idx));
    add_to_list(list, &turn);
  }
}

static void compare_best(const Judge *judge, move_sort_t sort_type,
                         JudgeStats *stats) {
  MoveList *move_list = move_list_create(1);
  char *cgp = game_get_cgp(judge->game, true);
  generate_with_engine(judge->game, move_list, MOVE_RECORD_BEST, sort_type);
  char *cgp_after = game_get_cgp(judge->game, true);
  if (!strings_equal(cgp, cgp_after)) {
    add_failure(stats, judge, "generating changed the game", NULL, NULL);
  }
  free(cgp);
  free(cgp_after);
  assert(move_list_get_count(move_list) == 1);
  const JudgeTurn generated = turn_from_move(move_list_get_move(move_list, 0));
  const JudgeTurn *best = &judge->best;
  stats->num_best++;
  stats->num_best_flips += turn_has_flip(best) ? 1 : 0;
  stats->num_best_swaps += turn_has_swap(best) ? 1 : 0;
  stats->num_best_swap_flips +=
      turn_has_flip(best) && turn_has_swap(best) ? 1 : 0;
  if (generated.equity != best->equity || generated.score != best->score) {
    add_failure(stats, judge, "wrong best turn", &generated, best);
  } else if (memcmp(&generated.id, &best->id, sizeof(TurnId)) != 0) {
    stats->num_ties_broken_differently++;
  }
  move_list_destroy(move_list);
}

static int compare_equities_descending(const void *left, const void *right) {
  const Equity first = *(const Equity *)left;
  const Equity second = *(const Equity *)right;
  return (first < second) - (first > second);
}

// The equities of the turns but passes, highest first.
static int get_sorted_equities(const ClassList *list, Equity *equities) {
  int count = 0;
  for (int turn_idx = 0; turn_idx < list->count; turn_idx++) {
    const JudgeTurn *turn = &list->turns[turn_idx].turn;
    if (turn->id.type != GAME_EVENT_PASS) {
      equities[count++] = turn->equity;
    }
  }
  if (count > 0) {
    qsort(equities, (size_t)count, sizeof(Equity), compare_equities_descending);
  }
  return count;
}

static void compare_equities(const Judge *judge, JudgeStats *stats,
                             const char *what, int parameter,
                             const MoveList *move_list, const Equity *expected,
                             int num_expected) {
  stats->num_other_records++;
  TurnList list = {0};
  add_moves(&list, move_list);
  ClassList classes = get_classes(&list, CLASS_TURN, false);
  Equity *equities = malloc_or_die(sizeof(Equity) * ((size_t)list.count + 1));
  const int num_generated = get_sorted_equities(&classes, equities);
  free(classes.turns);
  if (num_generated != num_expected ||
      memcmp(equities, expected, sizeof(Equity) * (size_t)num_expected) != 0) {
    char *message = get_formatted_string("wrong %s of %d", what, parameter);
    add_failure(stats, judge, message, NULL, NULL);
    free(message);
  }
  free(equities);
  free(list.turns);
}

// Compares the ways to record that leave turns out: the best few, those within
// some equity of the best, and the best up to a target.
static void compare_other_records(const Judge *judge, move_sort_t sort_type,
                                  turn_class_t turn_class, JudgeStats *stats) {
  static const int capacities[] = {1, 15, 100};
  static const int margins[] = {0, 2000, 15000};
  const int num_capacities = (int)(sizeof(capacities) / sizeof(capacities[0]));
  const int num_margins = (int)(sizeof(margins) / sizeof(margins[0]));
  ClassList classes = get_classes(&judge->turns, turn_class, true);
  Equity *expected =
      malloc_or_die(sizeof(Equity) * ((size_t)classes.count + 1));
  const int num_expected = get_sorted_equities(&classes, expected);
  free(classes.turns);
  if (num_expected == 0 || num_expected > JUDGE_MAX_OTHER_RECORDS) {
    free(expected);
    return;
  }
  for (int idx = 0; idx < num_capacities; idx++) {
    const int capacity = capacities[idx];
    MoveList *short_list = move_list_create(capacity);
    generate_with_engine(judge->game, short_list, MOVE_RECORD_ALL, sort_type);
    compare_equities(judge, stats, "short list", capacity, short_list, expected,
                     num_expected < capacity ? num_expected : capacity);
    move_list_destroy(short_list);
  }
  MoveList *move_list = move_list_create(num_expected + JUDGE_EXTRA_CAPACITY);
  for (int idx = 0; idx < num_margins; idx++) {
    const MoveGenArgs args = {
        .game = judge->game,
        .move_list = move_list,
        .move_record_type = MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST,
        .move_sort_type = sort_type,
        .eq_margin_movegen = margins[idx],
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&args);
    int num_within = 0;
    while (num_within < num_expected &&
           expected[num_within] >= expected[0] - margins[idx]) {
      num_within++;
    }
    compare_equities(judge, stats, "list within a margin", margins[idx],
                     move_list, expected, num_within);
  }
  if (sort_type == MOVE_SORT_EQUITY) {
    const Equity targets[] = {expected[0], expected[0] - 1,
                              expected[num_expected / 20],
                              expected[num_expected / 2]};
    const int num_targets = (int)(sizeof(targets) / sizeof(targets[0]));
    for (int idx = 0; idx < num_targets; idx++) {
      const MoveGenArgs args = {
          .game = judge->game,
          .move_list = move_list,
          .move_record_type = MOVE_RECORD_BEST,
          .move_sort_type = sort_type,
          .target_equity = targets[idx],
      };
      generate_moves(&args);
      const JudgeTurn turn = turn_from_move(move_list_get_move(move_list, 0));
      stats->num_other_records++;
      if ((turn.equity > targets[idx]) != (expected[0] > targets[idx]) ||
          turn.equity > expected[0]) {
        add_failure(stats, judge, "wrong side of a target", &turn,
                    &judge->best);
      }
    }
  }
  move_list_destroy(move_list);
  free(expected);
}

static void compare_generated_list(Judge *judge, move_sort_t sort_type,
                                   JudgeStats *stats) {
  MoveList *move_list =
      move_list_create(judge->turns.count + JUDGE_EXTRA_CAPACITY);
  generate_with_engine(judge->game, move_list, MOVE_RECORD_ALL, sort_type);
  TurnList generated = {0};
  add_moves(&generated, move_list);
  for (int move_idx = 0; move_idx < move_list_get_count(move_list);
       move_idx++) {
    const Move *move = move_list_get_move(move_list, move_idx);
    if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
        move_get_if_only(move).names_blanks != judge->allows_flips) {
      add_failure(stats, judge, "a play is wrong about naming its blanks",
                  &generated.turns[move_idx], NULL);
      break;
    }
  }
  move_list_destroy(move_list);
  const turn_class_t turn_class = compare_lists(judge, &generated, stats);
  free(generated.turns);
  compare_other_records(judge, sort_type, turn_class, stats);
}

static bool can_compare_list(const Judge *judge) {
  return judge->num_turns < (judge->lists_every_order ? JUDGE_MAX_LISTED_ORDERS
                                                      : JUDGE_MAX_LISTED);
}

static void count_turns(const Judge *judge, JudgeStats *stats) {
  stats->num_flips += judge->num_flips;
  stats->num_flips_of_49 += judge->num_flips_of_49;
  stats->num_flips_of_exactly_50 += judge->num_flips_of_exactly_50;
  stats->num_empty_bags += judge->bag_count == 0 ? 1 : 0;
  int num_fake_blanks = 0;
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      num_fake_blanks += judge->start.squares[row][col].tile_under != 0 ? 1 : 0;
    }
  }
  if (num_fake_blanks > stats->max_fake_blanks) {
    stats->max_fake_blanks = num_fake_blanks;
  }
  for (int turn_idx = 0; turn_idx < judge->turns.count; turn_idx++) {
    const JudgeTurn *turn = &judge->turns.turns[turn_idx];
    stats->num_swaps += turn_has_swap(turn) ? 1 : 0;
    if (turn_has_flip(turn) &&
        get_unblanked_machine_letter(turn->id.tiles[turn->id.flipped_index]) ==
            turn->id.flipped_tile) {
      stats->num_same_letter_flips++;
    }
  }
}

// ---------------------------------------------------------------------------
// Checks of the brute force

// Loads the judge's position, with the swap that it has made, into a game of
// the ordinary variant of the same words, as if fake blanks were real ones.
// With flipped, that tile of the rack is a blank too.
static void load_plain_game(const Judge *judge, Game *plain_game,
                            MachineLetter flipped) {
  const Game *game = judge->game;
  Board *board = game_get_board(plain_game);
  board_copy(board, game_get_board(game));
  if (judge->swap.swap_taken != 0) {
    board_set_letter(board, judge->swap.swap_row, judge->swap.swap_col,
                     judge->swap.swap_given);
  }
  game_gen_all_cross_sets(plain_game);
  bag_copy(game_get_bag(plain_game), game_get_bag(game));
  const int on_turn = game_get_player_on_turn_index(game);
  game_set_player_on_turn_index(plain_game, on_turn);
  rack_copy(player_get_rack(game_get_player(plain_game, 1 - on_turn)),
            player_get_rack(game_get_player(game, 1 - on_turn)));
  Rack *rack = player_get_rack(game_get_player(plain_game, on_turn));
  rack_reset(rack);
  for (int ml = 0; ml < judge->ld_size; ml++) {
    rack_add_letters(rack, (MachineLetter)ml, judge->position.rack[ml]);
  }
  if (flipped != 0) {
    rack_take_letter(rack, flipped);
    rack_add_letter(rack, BLANK_MACHINE_LETTER);
  }
}

// Adds the turns after the judge's swap with flipped as the flipped tile, or 0
// for none, made from the plays that the other game generates. Returns whether
// there was room for them all.
static bool compose_turns_after_swap(const Judge *judge, Game *plain_game,
                                     MachineLetter flipped, MoveList *move_list,
                                     move_sort_t sort_type, TurnList *list) {
  load_plain_game(judge, plain_game, flipped);
  generate_with_engine(plain_game, move_list, MOVE_RECORD_ALL, sort_type);
  if (move_list_get_count(move_list) == move_list_get_capacity(move_list)) {
    return false;
  }
  for (int move_idx = 0; move_idx < move_list_get_count(move_list);
       move_idx++) {
    JudgeTurn turn = turn_from_move(move_list_get_move(move_list, move_idx));
    turn.id.swap_row = judge->swap.swap_row;
    turn.id.swap_col = judge->swap.swap_col;
    turn.id.swap_given = judge->swap.swap_given;
    turn.id.swap_taken = judge->swap.swap_taken;
    if (flipped == 0) {
      add_to_list(list, &turn);
      continue;
    }
    if (turn.id.type != GAME_EVENT_TILE_PLACEMENT_MOVE ||
        turn.score < int_to_equity(JUDGE_MIN_FLIP_SCORE)) {
      continue;
    }
    // Any of the blanks can be the one upside down.
    turn.id.flipped_tile = flipped;
    for (int offset = 0; offset < turn.id.length; offset++) {
      if (get_is_blanked(turn.id.tiles[offset])) {
        turn.id.flipped_index = (uint8_t)offset;
        add_to_list(list, &turn);
      }
    }
  }
  return true;
}

// Compares the turns that the search found with those that the ordinary game's
// generator gives after each swap and for each tile flipped. That doesn't do
// for the best orders of a first play: one with the most equity can score too
// little for a flip when another doesn't.
static void compare_with_composed(Judge *judge, Game *plain_game,
                                  MoveList *move_list, move_sort_t sort_type,
                                  JudgeStats *stats) {
  assert(judge->lists_every_order || !judge->words_are_in_any_order ||
         !judge->is_opening);
  TurnList composed = {0};
  bool has_all_turns = true;
  for (int square_idx = -1; square_idx < BOARD_DIM * BOARD_DIM; square_idx++) {
    if (!make_judge_swap(judge, square_idx < 0 ? -1 : square_idx / BOARD_DIM,
                         square_idx < 0 ? 0 : square_idx % BOARD_DIM)) {
      continue;
    }
    for (int ml = 0; ml < judge->ld_size && has_all_turns; ml++) {
      // 0 is for no flip, as a real blank can't be one.
      if (ml == 0 || judge->position.rack[ml] > 0) {
        has_all_turns =
            compose_turns_after_swap(judge, plain_game, (MachineLetter)ml,
                                     move_list, sort_type, &composed);
      }
    }
  }
  if (has_all_turns) {
    (void)compare_lists(judge, &composed, stats);
  } else {
    stats->num_long_lists++;
  }
  free(composed.turns);
}

// Asks the engine to read some of the turns as they are typed: each must be the
// same turn, with the same score, and no phony.
static void compare_with_validation(const Judge *judge, XoshiroPRNG *prng,
                                    JudgeStats *stats) {
  ErrorStack *error_stack = error_stack_create();
  for (int check_idx = 0; check_idx < JUDGE_NUM_VALIDATED; check_idx++) {
    const JudgeTurn *turn =
        &judge->turns.turns[prng_get_random_number(prng, judge->turns.count)];
    Move move;
    turn_to_move(turn, &move);
    StringBuilder *sb = string_builder_create();
    string_builder_add_ucgi_move(sb, &move, game_get_board(judge->game),
                                 judge->ld);
    ValidatedMoves *vms = validated_moves_create(
        judge->game, game_get_player_on_turn_index(judge->game),
        string_builder_peek(sb), false, true, error_stack);
    stats->num_validated++;
    if (!error_stack_is_empty(error_stack)) {
      error_stack_print_and_reset(error_stack);
      add_failure(stats, judge, "refused as a typed move", NULL, turn);
    } else {
      const JudgeTurn validated =
          turn_from_move(validated_moves_get_move(vms, 0));
      if (validated.score != turn->score ||
          memcmp(&validated.id, &turn->id, sizeof(TurnId)) != 0) {
        add_failure(stats, judge, "read as another move", &validated, turn);
      }
    }
    validated_moves_destroy(vms);
    string_builder_destroy(sb);
  }
  error_stack_destroy(error_stack);
}

// Checks that the comparison sees what can be wrong with a list.
static void check_comparison(Judge *judge) {
  assert(judge->turns.count > 10);
  for (int fault_idx = 0; fault_idx < JUDGE_NUM_LIST_FAULTS; fault_idx++) {
    TurnList list = {0};
    for (int turn_idx = 0; turn_idx < judge->turns.count; turn_idx++) {
      add_to_list(&list, &judge->turns.turns[turn_idx]);
    }
    JudgeTurn *turn = &list.turns[list.count / 2];
    switch (fault_idx) {
    case 1:
      list.count--;
      break;
    case 2: {
      const JudgeTurn copy = *turn;
      add_to_list(&list, &copy);
      break;
    }
    case 3:
      turn->score++;
      break;
    case 4:
      turn->equity--;
      break;
    default:
      break;
    }
    JudgeStats stats = {.is_quiet = true};
    (void)compare_lists(judge, &list, &stats);
    assert((stats.num_failures > 0) == (fault_idx > 0));
    free(list.turns);
  }
}

// Compares the best orders of the tiles with the best of every order.
static void check_best_orders(Judge *judge, const Game *game,
                              move_sort_t sort_type, JudgeStats *stats) {
  assert(judge->words_are_in_any_order && !judge->lists_every_order);
  judge->lists_every_order = true;
  find_turns(judge, game, sort_type, true);
  assert(judge->turns.count < JUDGE_MAX_LISTED);
  const Equity best_equity = judge->best.equity;
  ClassList expected = get_classes(&judge->turns, CLASS_TILES, true);
  judge->lists_every_order = false;
  find_turns(judge, game, sort_type, true);
  assert(judge->best.equity == best_equity);
  ClassList found = get_classes(&judge->turns, CLASS_TILES, false);
  compare_classes(judge, &found, &expected, stats);
  free(expected.turns);
  free(found.turns);
}

// ---------------------------------------------------------------------------
// Running a variant

typedef struct JudgeSetup {
  // Or classic or wordsmog, whose turns are those without a flip or swap.
  const char *variant;
  // Of each player, with a plus sign between two.
  const char *lexicon;
  // A lexicon with the same words, spelled.
  const char *words_lexicon;
  const char *more_settings;
  uint64_t seed;
  int num_games;
  // The most blanks in a random rack.
  int max_blanks;
  bool uses_wmp;
  // Checks the brute force instead of the generator.
  bool checks_judge;
  // Checks each hand-made position in one way instead of four.
  bool is_quick;
} JudgeSetup;

typedef struct JudgeRun {
  const JudgeSetup *setup;
  Judge *judge;
  Config *config;
  Game *game;
  // The ordinary variant of the same words, for checking the brute force.
  Config *plain_config;
  Game *plain_game;
  MoveList *plain_list;
  BestMoveCarry *carry;
  XoshiroPRNG *prng;
  JudgeStats stats;
} JudgeRun;

static Config *create_variant_config(const char *variant, const char *lexicon,
                                     bool uses_wmp, const char *more_settings) {
  const char *plus = strchr(lexicon, '+');
  char *lexica = plus == NULL ? get_formatted_string("-lex %s", lexicon)
                              : get_formatted_string("-l1 %.*s -l2 %s",
                                                     (int)(plus - lexicon),
                                                     lexicon, plus + 1);
  char *settings =
      get_formatted_string(JUDGE_SETTINGS "%s -wmp %s -var %s %s", lexica,
                           uses_wmp ? "true" : "false", variant, more_settings);
  Config *config = config_create_or_die(settings);
  free(settings);
  free(lexica);
  return config;
}

static void start_run(JudgeRun *run, const JudgeSetup *setup) {
  const bool words_are_in_any_order = strings_equal(setup->variant, "lonify") ||
                                      strings_equal(setup->variant, "wordsmog");
  *run = (JudgeRun){.setup = setup};
  run->config = create_variant_config(setup->variant, setup->lexicon,
                                      setup->uses_wmp, setup->more_settings);
  run->game = config_game_create(run->config);
  run->judge =
      create_judge(config_get_data_paths(run->config), setup->words_lexicon,
                   game_is_if_only(run->game), words_are_in_any_order,
                   words_are_in_any_order && !setup->uses_wmp);
  if (setup->checks_judge) {
    run->plain_config = create_variant_config(
        words_are_in_any_order ? "wordsmog" : "classic", setup->lexicon,
        setup->uses_wmp, setup->more_settings);
    run->plain_game = config_game_create(run->plain_config);
    run->plain_list = move_list_create(JUDGE_MAX_LISTED_ORDERS);
  }
  run->carry = best_move_carry_create(JUDGE_CARRY_BUCKETS, true);
  run->prng = prng_create(setup->seed);
}

static void end_run(JudgeRun *run) {
  const JudgeStats *stats = &run->stats;
  const JudgeSetup *setup = run->setup;
  printf("%s, %s %s a wordmap, %dx%d%s%s%s: %d positions, up to %d fake "
         "blanks, %d with no tiles in the bag\n",
         setup->variant, setup->lexicon, setup->uses_wmp ? "with" : "without",
         BOARD_DIM, BOARD_DIM, setup->more_settings[0] == '\0' ? "" : ", ",
         setup->more_settings, setup->checks_judge ? ", brute force alone" : "",
         stats->num_positions, stats->max_fake_blanks, stats->num_empty_bags);
  printf("  best turns: %d, %d with a flip, %d with a swap, %d with both, %d "
         "that break a tie differently\n",
         stats->num_best, stats->num_best_flips, stats->num_best_swaps,
         stats->num_best_swap_flips, stats->num_ties_broken_differently);
  printf("  lists: %d (%d too long to compare) with %lld entries; by what an "
         "entry is for:",
         stats->num_lists, stats->num_long_lists,
         (long long)stats->num_compared);
  for (int class_idx = 0; class_idx < NUM_CLASSES; class_idx++) {
    printf(" %s %d%s", class_names[class_idx],
           stats->num_lists_by_class[class_idx],
           class_idx == NUM_CLASSES - 1 ? "\n" : ",");
  }
  printf("  legal: %lld with a flip (%lld for exactly 50, and %lld plays left "
         "out for 49), %lld with a swap, %d with a flip for its own letter\n",
         (long long)stats->num_flips, (long long)stats->num_flips_of_exactly_50,
         (long long)stats->num_flips_of_49, (long long)stats->num_swaps,
         stats->num_same_letter_flips);
  printf("  %d other ways to record, %d best turns with a carry, %d turns read "
         "as typed moves; %d FAILURES\n",
         stats->num_other_records, stats->num_carried, stats->num_validated,
         stats->num_failures);
  for (int kind_idx = 0; kind_idx < JUDGE_MAX_FAILURE_KINDS; kind_idx++) {
    const FailureKind *kind = &stats->failure_kinds[kind_idx];
    if (kind->count > 0) {
      printf("    %d: %s\n", kind->count, kind->what);
    }
  }
  (void)fflush(stdout);
  assert(stats->num_failures == 0);
  prng_destroy(run->prng);
  best_move_carry_destroy(run->carry);
  move_list_destroy(run->plain_list);
  game_destroy(run->plain_game);
  config_destroy(run->plain_config);
  destroy_judge(run->judge);
  game_destroy(run->game);
  config_destroy(run->config);
}

static int get_random(const JudgeRun *run, int limit) {
  return (int)prng_get_random_number(run->prng, (uint64_t)limit);
}

static Rack *get_rack_on_turn(const Game *game) {
  return player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
}

// Finds the turns of a position, and checks them or the generator with them.
static void check_position(JudgeRun *run, const Game *game,
                           move_sort_t sort_type) {
  Judge *judge = run->judge;
  JudgeStats *stats = &run->stats;
  const Rack *rack = get_rack_on_turn(game);
  const bool is_large_rack =
      rack_get_total_letters(rack) > JUDGE_MAX_SMALL_RACK;
  const bool has_blank = rack_get_letter(rack, BLANK_MACHINE_LETTER) > 0;
  // There are too many orders of a large rack to list. The best is the same as
  // the best of the best orders.
  const bool lists_every_order = judge->lists_every_order;
  const bool lists_turns = !lists_every_order || !is_large_rack;
  judge->lists_every_order = lists_every_order && lists_turns;
  find_turns(judge, game, sort_type, true);
  stats->num_positions++;
  count_turns(judge, stats);
  const bool compares_list = lists_turns && can_compare_list(judge);
  stats->num_long_lists += compares_list ? 0 : 1;
  if (!run->setup->checks_judge) {
    compare_best(judge, sort_type, stats);
    if (compares_list) {
      compare_generated_list(judge, sort_type, stats);
    }
  } else {
    if (compares_list && (!judge->words_are_in_any_order ||
                          judge->lists_every_order || !judge->is_opening)) {
      compare_with_composed(judge, run->plain_game, run->plain_list, sort_type,
                            stats);
    }
    compare_with_validation(judge, run->prng, stats);
    if (judge->words_are_in_any_order && !lists_every_order && !is_large_rack &&
        !has_blank) {
      check_best_orders(judge, game, sort_type, stats);
    }
  }
  judge->lists_every_order = lists_every_order;
}

// Gives the player on turn random tiles, some of them blanks. Often one is the
// letter of a fake blank on the board, for a swap.
static void draw_random_rack(const JudgeRun *run, const Game *game,
                             int num_tiles, int num_blanks) {
  const LetterDistribution *ld = game_get_ld(game);
  const Board *board = game_get_board(game);
  Rack *rack = get_rack_on_turn(game);
  rack_reset(rack);
  rack_add_letters(rack, BLANK_MACHINE_LETTER, num_blanks);
  const int num_naturals =
      ld_get_total_tiles(ld) - ld_get_dist(ld, BLANK_MACHINE_LETTER);
  for (int tile_idx = num_blanks; tile_idx < num_tiles; tile_idx++) {
    int pick = get_random(run, num_naturals);
    MachineLetter ml = 1;
    while (pick >= ld_get_dist(ld, ml)) {
      pick -= ld_get_dist(ld, ml);
      ml++;
    }
    if (tile_idx == num_blanks && get_random(run, 4) > 0) {
      const int first_square = get_random(run, BOARD_DIM * BOARD_DIM);
      for (int idx = 0; idx < BOARD_DIM * BOARD_DIM; idx++) {
        const int square_idx = (first_square + idx) % (BOARD_DIM * BOARD_DIM);
        const int row = square_idx / BOARD_DIM;
        const int col = square_idx % BOARD_DIM;
        if (board_get_tile_under_fake_blank(board, row, col) != 0) {
          ml = get_unblanked_machine_letter(board_get_letter(board, row, col));
          break;
        }
      }
    }
    rack_add_letter(rack, ml);
  }
}

// Leaves at most num_tiles tiles in the bag.
static void cut_bag(const Game *game, int num_tiles) {
  Bag *bag = game_get_bag(game);
  const int num_in_bag = bag_get_letters(bag);
  if (num_in_bag <= num_tiles) {
    return;
  }
  MachineLetter *tiles =
      malloc_or_die(sizeof(MachineLetter) * (size_t)num_in_bag);
  bag_peek_tiles(bag, tiles);
  bag_set_to_tiles(bag, tiles, num_tiles);
  free(tiles);
}

static void check_random_rack(JudgeRun *run, const Game *game, int num_tiles,
                              int num_blanks) {
  Game *other_game = game_duplicate(game);
  draw_random_rack(run, other_game, num_tiles, num_blanks);
  const int bag_choice = get_random(run, 5);
  if (bag_choice == 0) {
    cut_bag(other_game, 0);
  } else if (bag_choice == 1) {
    cut_bag(other_game, 1 + get_random(run, 2 * RACK_SIZE));
  }
  check_position(run, other_game,
                 get_random(run, 3) == 0 ? MOVE_SORT_SCORE : MOVE_SORT_EQUITY);
  game_destroy(other_game);
}

// Compares the best turns found with a carry, as in the playouts of a
// simulation, and without one: for one rack on the boards that several turns of
// the position give.
static void compare_carried(JudgeRun *run, const Game *game) {
  const TurnList *turns = &run->judge->turns;
  JudgeStats *stats = &run->stats;
  best_move_carry_reset(run->carry);
  MoveList *plain_list = move_list_create(1);
  MoveList *carried_list = move_list_create(1);
  Rack rack;
  rack_set_dist_size_and_reset(&rack, run->judge->ld_size);
  for (int board_idx = 0; board_idx < JUDGE_NUM_CARRY_BOARDS; board_idx++) {
    Move move;
    turn_to_move(&turns->turns[get_random(run, turns->count)], &move);
    Game *playout = game_duplicate(game);
    play_move(&move, playout, NULL);
    if (!game_over(playout) && !bag_is_empty(game_get_bag(playout))) {
      if (rack_is_empty(&rack)) {
        draw_random_rack(run, playout, RACK_SIZE, get_random(run, 2));
        rack_copy(&rack, get_rack_on_turn(playout));
      }
      rack_copy(get_rack_on_turn(playout), &rack);
      generate_with_engine(playout, plain_list, MOVE_RECORD_BEST,
                           MOVE_SORT_EQUITY);
      const JudgeTurn plain = turn_from_move(move_list_get_move(plain_list, 0));
      // The second time the carry knows the board.
      for (int repeat_idx = 0; repeat_idx < 2; repeat_idx++) {
        const MoveGenArgs args = {
            .game = playout,
            .move_list = carried_list,
            .move_record_type = MOVE_RECORD_BEST,
            .move_sort_type = MOVE_SORT_EQUITY,
            .target_equity = EQUITY_MAX_VALUE,
            .best_move_carry = run->carry,
        };
        generate_moves(&args);
        const JudgeTurn carried =
            turn_from_move(move_list_get_move(carried_list, 0));
        stats->num_carried++;
        if (carried.equity != plain.equity || carried.score != plain.score ||
            memcmp(&carried.id, &plain.id, sizeof(TurnId)) != 0) {
          add_failure(stats, run->judge,
                      "best turn with a carry differs, on the board after a "
                      "turn of this position,",
                      &carried, &plain);
        }
      }
    }
    game_destroy(playout);
  }
  move_list_destroy(plain_list);
  move_list_destroy(carried_list);
}

// A turn that was found to play next: often one with a flip or a swap, so that
// the board has fake blanks, and otherwise the best or any.
static JudgeTurn choose_turn(const JudgeRun *run) {
  const Judge *judge = run->judge;
  const int choice = get_random(run, 10);
  if (choice >= 7 || judge->turns.count == 0) {
    return judge->best;
  }
  const int first_idx = get_random(run, judge->turns.count);
  for (int idx = 0; idx < judge->turns.count; idx++) {
    const JudgeTurn *turn =
        &judge->turns.turns[(first_idx + idx) % judge->turns.count];
    if (turn->id.type == GAME_EVENT_TILE_PLACEMENT_MOVE &&
        (choice == 0 || (choice < 6 && turn_has_flip(turn)) ||
         (choice == 6 && turn_has_swap(turn)))) {
      return *turn;
    }
  }
  return judge->best;
}

// Plays games with the judge's turns, so that the positions don't depend on the
// generator.
static void check_games(JudgeRun *run) {
  const JudgeSetup *setup = run->setup;
  Game *game = run->game;
  for (int game_idx = 0; game_idx < setup->num_games; game_idx++) {
    game_reset(game);
    game_seed(game, setup->seed + (uint64_t)game_idx);
    draw_starting_racks(game);
    for (int turn_idx = 0; turn_idx < JUDGE_MAX_TURNS && !game_over(game);
         turn_idx++) {
      const int num_small_tiles = 1 + get_random(run, JUDGE_MAX_SMALL_RACK);
      const int max_blanks = setup->max_blanks < num_small_tiles
                                 ? setup->max_blanks
                                 : num_small_tiles;
      check_random_rack(run, game, num_small_tiles,
                        get_random(run, max_blanks + 1));
      if (turn_idx % 3 == 0) {
        check_random_rack(run, game, RACK_SIZE - get_random(run, 2),
                          get_random(run, setup->max_blanks + 1));
      }
      check_position(run, game, MOVE_SORT_EQUITY);
      if (!setup->checks_judge) {
        compare_carried(run, game);
      }
      const JudgeTurn turn = choose_turn(run);
      Move move;
      turn_to_move(&turn, &move);
      play_move(&move, game, NULL);
    }
  }
}

typedef struct JudgePositionCase {
  // For a 15x15 board, with the tiles under the blanks.
  const char *board;
  const char *racks[JUDGE_RACKS_PER_POSITION];
} JudgePositionCase;

static const JudgePositionCase judge_positions[JUDGE_NUM_POSITIONS] = {
    // The first play, whose vowels cost something beside bonus squares.
    {"15/15/15/15/15/15/15/15/15/15/15/15/15/15/15",
     {"QI", "AENQRST", "AEINRST", "JKQZAAX", "AEIOU?Q", "ZEBRAS?", "EEEFEZE",
      "??QZ"}},
    // An S that is a Q. SAE? and the like have a swap, and so do bingos.
    {"15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15/Q",
     {"S", "SE", "SU?", "ADQRTUZ", "IISTU?Z", "ACEHKRS", "EIRSTUY", "BCDFGHS"}},
    // Taking the E makes RELIANT, LATRINE and so on of the rack.
    {"15/15/15/15/15/15/15/3RETAINs5/15/15/15/15/15/15/15/E",
     {"AILNRTS", "S", "SS", "SSE", "AILNRT", "S?", "ILNRTSS", "AILNRTU"}},
    // Four blanks: an A that is a V, an E and an I that are Is, and a real one.
    {"15/15/15/9F5/9a5/9C5/9E5/3ReTAiNs5/15/15/15/15/15/15/15/VII?",
     {"I", "AEI", "IIAE", "AEINRST", "A?", "ADQUZEI", "EJOKSI?", "SSSS"}},
    // Two that are the same, for swaps on one or the other.
    {"15/15/15/15/15/15/15/5sEAs6/15/15/15/15/15/15/15/VV",
     {"S", "SS", "AELSRYS", "SZQI", "S??", "GHIKNST", "QUIZEDS", "NORMALS"}},
    // Along the edges. The O, the Z and the A are under an A, an N and an A.
    {"CaTS10E/14A/14R/14n/14E/14D/15/6RaTED4/15/15/D14/O14/G14/S11QAT/15/OZA",
     {"N", "AN", "ANZOX", "A?", "AANNQ", "JUNIPER", "HOTDOGN", "OXYPHEN"}},
    // Words side by side, where plays make many.
    {"15/15/15/15/15/5tOE7/4PHoNE6/3BEAT8/2RElIC8/4SOD8/15/15/15/15/15/RLT",
     {"T", "OL", "T?", "ZLOTYCH", "JTOXLEQ", "AEIOUTL", "TOLNE", "QIZOT"}},
};

// The CGP of a 15x15 board with the tiles under its blanks, for a board of this
// size, with the squares added on the right and at the bottom.
static char *make_judge_cgp(const char *board) {
  // NOLINTNEXTLINE(misc-redundant-expression)
  const int num_added = BOARD_DIM - DEFAULT_BOARD_DIM;
  StringBuilder *sb = string_builder_create();
  StringSplitter *rows = split_string(board, '/', false);
  const int num_rows = string_splitter_get_number_of_items(rows);
  for (int row = 0; row < DEFAULT_BOARD_DIM; row++) {
    const char *squares = string_splitter_get_item(rows, row);
    const char *last_letter = squares;
    for (const char *next = squares; *next != '\0'; next++) {
      if (*next < '0' || *next > '9') {
        last_letter = next + 1;
      }
    }
    const int num_empty = (int)strtol(last_letter, NULL, 10) + num_added;
    string_builder_add_formatted_string(sb, "%s%.*s", row == 0 ? "" : "/",
                                        (int)(last_letter - squares), squares);
    if (num_empty > 0) {
      string_builder_add_int(sb, num_empty);
    }
  }
  for (int row = 0; row < num_added; row++) {
    string_builder_add_formatted_string(sb, "/%d", BOARD_DIM);
  }
  if (num_rows > DEFAULT_BOARD_DIM) {
    string_builder_add_formatted_string(
        sb, "/%s", string_splitter_get_item(rows, DEFAULT_BOARD_DIM));
  }
  string_builder_add_string(sb, " / 0/0 0");
  string_splitter_destroy(rows);
  return string_builder_dump_and_destroy(sb, NULL);
}

static void load_position_case(const JudgeRun *run, const char *board,
                               const char *rack) {
  char *cgp = make_judge_cgp(board);
  load_cgp_or_die(run->game, cgp);
  free(cgp);
  const int num_tiles = rack_set_to_string(game_get_ld(run->game),
                                           get_rack_on_turn(run->game), rack);
  assert(num_tiles > 0);
}

static void check_position_cases(JudgeRun *run) {
  if (rack_set_to_string(game_get_ld(run->game), get_rack_on_turn(run->game),
                         "QVX") < 0) {
    // They are for English tiles.
    return;
  }
  for (int position_idx = 0; position_idx < JUDGE_NUM_POSITIONS;
       position_idx++) {
    const JudgePositionCase *position = &judge_positions[position_idx];
    if (!run->judge->allows_flips && position_idx > 0) {
      // The rest have fake blanks.
      return;
    }
    for (int rack_idx = 0; rack_idx < JUDGE_RACKS_PER_POSITION; rack_idx++) {
      load_position_case(run, position->board, position->racks[rack_idx]);
      const int only_way =
          run->setup->is_quick ? (position_idx + rack_idx) % 4 : -1;
      if (only_way <= 0) {
        check_position(run, run->game, MOVE_SORT_EQUITY);
      }
      if (only_way < 0 || only_way == 1) {
        check_position(run, run->game, MOVE_SORT_SCORE);
      }
      // Too few tiles for an exchange, by one, and then none, for an opponent
      // with some left.
      cut_bag(run->game, 2 * RACK_SIZE - 1);
      if (only_way < 0 || only_way == 2) {
        check_position(run, run->game, MOVE_SORT_EQUITY);
      }
      cut_bag(run->game, 0);
      const int on_turn = game_get_player_on_turn_index(run->game);
      rack_set_to_string(
          game_get_ld(run->game),
          player_get_rack(game_get_player(run->game, 1 - on_turn)), "DEQ");
      if (only_way < 0 || only_way == 3) {
        check_position(run, run->game, MOVE_SORT_EQUITY);
      }
    }
  }
}

static void run_setup(const JudgeSetup *setup) {
  JudgeRun run;
  start_run(&run, setup);
  check_position_cases(&run);
  check_games(&run);
  end_run(&run);
}

// ---------------------------------------------------------------------------
// Positions whose turns were found by hand

static int count_kept_turns(const Judge *judge, bool with_swap,
                            game_event_t type) {
  int count = 0;
  for (int turn_idx = 0; turn_idx < judge->turns.count; turn_idx++) {
    const JudgeTurn *turn = &judge->turns.turns[turn_idx];
    if (turn->id.type == type && turn_has_swap(turn) == with_swap) {
      count++;
    }
  }
  return count;
}

static void check_judge_by_hand(void) {
  const JudgeSetup if_only_setup = {.variant = "ifonly",
                                    .lexicon = "CSW21",
                                    .words_lexicon = "CSW21",
                                    .more_settings = ""};
  JudgeRun run;
  start_run(&run, &if_only_setup);
  Judge *judge = run.judge;
  // QI covers the start square in two ways. Three exchanges and a pass.
  load_position_case(&run, judge_positions[0].board, "QI");
  find_turns(judge, run.game, MOVE_SORT_EQUITY, true);
  assert(judge->turns.count == 6);
  assert(judge->best.score == int_to_equity(22));

  // With RETAINs, whose S is a Q, an S makes ES, AS, IS, ST and SI. After the
  // swap, the Q makes QI. Each way there are one exchange and a pass.
  load_position_case(&run, judge_positions[1].board, "S");
  find_turns(judge, run.game, MOVE_SORT_SCORE, true);
  assert(judge->turns.count == 10);
  assert(count_kept_turns(judge, false, GAME_EVENT_TILE_PLACEMENT_MOVE) == 5);
  assert(count_kept_turns(judge, false, GAME_EVENT_EXCHANGE) == 1);
  assert(count_kept_turns(judge, false, GAME_EVENT_PASS) == 1);
  assert(count_kept_turns(judge, true, GAME_EVENT_TILE_PLACEMENT_MOVE) == 1);
  assert(count_kept_turns(judge, true, GAME_EVENT_EXCHANGE) == 1);
  assert(count_kept_turns(judge, true, GAME_EVENT_PASS) == 1);
  assert(turn_has_swap(&judge->best));
  assert(judge->best.id.num_tiles == 1 && judge->best.id.length == 2);
  assert(judge->best.score >= int_to_equity(11));

  // No bingo without the E.
  load_position_case(&run, judge_positions[2].board, "AILNRTS");
  find_turns(judge, run.game, MOVE_SORT_EQUITY, true);
  assert(turn_has_swap(&judge->best));
  assert(judge->best.id.num_tiles == RACK_SIZE);
  check_comparison(judge);
  end_run(&run);

  const JudgeSetup lonify_setup = {.variant = "lonify",
                                   .lexicon = "CSW21_alpha",
                                   .words_lexicon = "CSW21",
                                   .more_settings = ""};
  start_run(&run, &lonify_setup);
  // Before and after E, A, I and T, and RETAINS with an S is an anagram of
  // STAINERS. Q goes on either side of the I.
  load_position_case(&run, judge_positions[1].board, "S");
  find_turns(run.judge, run.game, MOVE_SORT_SCORE, true);
  assert(count_kept_turns(run.judge, false, GAME_EVENT_TILE_PLACEMENT_MOVE) ==
         10);
  assert(count_kept_turns(run.judge, true, GAME_EVENT_TILE_PLACEMENT_MOVE) ==
         2);
  assert(run.judge->turns.count == 16);
  check_comparison(run.judge);
  end_run(&run);
}

// Returns what comes after a word at the start of a line, or NULL.
static const char *get_case_value(const char *line, const char *word) {
  while (*line == ' ') {
    line++;
  }
  if (!has_prefix(word, line)) {
    return NULL;
  }
  line += string_length(word);
  if (*line != ' ') {
    return NULL;
  }
  while (*line == ' ') {
    line++;
  }
  return line;
}

typedef struct CaseRun {
  char *variant;
  JudgeRun *if_only_run;
  JudgeRun *lonify_run;
  Game *game;
  int num_moves;
  int num_phonies;
} CaseRun;

// Checks a move of the cases file. One that the engine reads must be legal by
// the judge if the case takes it, and none of the turns found if it doesn't. A
// phony is one that it doesn't. Then plays it, if it is taken.
static void check_case_move(CaseRun *case_run, const char *move_string,
                            bool is_taken) {
  JudgeRun *run = strings_equal(case_run->variant, "lonify")
                      ? case_run->lonify_run
                      : case_run->if_only_run;
  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *vms = validated_moves_create(
      case_run->game, game_get_player_on_turn_index(case_run->game),
      move_string, true, true, error_stack);
  const bool is_read = error_stack_is_empty(error_stack);
  error_stack_destroy(error_stack);
  if (!is_read) {
    assert(!is_taken);
    validated_moves_destroy(vms);
    return;
  }
  Judge *judge = run->judge;
  const Move *move = validated_moves_get_move(vms, 0);
  const JudgeTurn turn = turn_from_move(move);
  const bool is_legal = !validated_moves_is_phony(vms, 0);
  assert(is_taken || !is_legal);
  // The best order of each set of tiles is enough for finding these.
  judge->lists_every_order = false;
  find_turns(judge, case_run->game, MOVE_SORT_SCORE, true);
  JudgeTurn judged = turn;
  const verdict_t verdict = judge_turn(judge, &judged);
  bool is_found = false;
  for (int turn_idx = 0; turn_idx < judge->turns.count; turn_idx++) {
    const JudgeTurn *found = &judge->turns.turns[turn_idx];
    is_found = is_found || memcmp(&found->id, &turn.id, sizeof(TurnId)) == 0;
  }
  if ((verdict == VERDICT_LEGAL) != is_legal ||
      (is_legal && judged.score != turn.score) ||
      (!judge->words_are_in_any_order && is_found != is_legal)) {
    char *what = get_formatted_string("judged %s, and %s in the list",
                                      verdict_names[verdict],
                                      is_found ? "is" : "is not");
    add_failure(&run->stats, judge, what, &turn, &judged);
    free(what);
  }
  case_run->num_moves++;
  case_run->num_phonies += is_legal ? 0 : 1;
  if (is_taken) {
    play_move_without_drawing_tiles(move, case_run->game);
  }
  validated_moves_destroy(vms);
}

// Checks the moves of test/if_only_cases.txt, whose rules were worked out by
// hand.
static void check_cases_file(void) {
  const JudgeSetup if_only_setup = {.variant = "ifonly",
                                    .lexicon = "CSW21",
                                    .words_lexicon = "CSW21",
                                    .more_settings = ""};
  const JudgeSetup lonify_setup = {.variant = "lonify",
                                   .lexicon = "CSW21_alpha",
                                   .words_lexicon = "CSW21",
                                   .more_settings = ""};
  JudgeRun if_only_run;
  JudgeRun lonify_run;
  start_run(&if_only_run, &if_only_setup);
  start_run(&lonify_run, &lonify_setup);
  CaseRun case_run = {.if_only_run = &if_only_run, .lonify_run = &lonify_run};
  char *text = get_string_from_file_or_die(JUDGE_CASES_FILENAME);
  StringSplitter *lines = split_string_by_newline(text, true);
  free(text);
  const int num_lines = string_splitter_get_number_of_items(lines);
  char *bingo_bonus = string_duplicate("50");
  for (int line_idx = 0; line_idx < num_lines; line_idx++) {
    const char *line = string_splitter_get_item(lines, line_idx);
    const char *value = get_case_value(line, "case");
    if (value != NULL) {
      free(bingo_bonus);
      bingo_bonus = string_duplicate("50");
      free(case_run.variant);
      case_run.variant = NULL;
      game_destroy(case_run.game);
      case_run.game = NULL;
      continue;
    }
    value = get_case_value(line, "variant");
    if (value != NULL) {
      free(case_run.variant);
      case_run.variant = string_duplicate(value);
      continue;
    }
    value = get_case_value(line, "bingo_bonus");
    if (value != NULL) {
      free(bingo_bonus);
      bingo_bonus = string_duplicate(value);
      continue;
    }
    value = get_case_value(line, "cgp");
    if (value != NULL && case_run.variant != NULL &&
        !strings_equal(case_run.variant, "classic")) {
      Config *config = strings_equal(case_run.variant, "lonify")
                           ? lonify_run.config
                           : if_only_run.config;
      char *command = get_formatted_string("set -bb %s", bingo_bonus);
      load_and_exec_config_or_die(config, command);
      free(command);
      game_destroy(case_run.game);
      case_run.game = config_game_create(config);
      ErrorStack *error_stack = error_stack_create();
      game_load_cgp(case_run.game, value, error_stack);
      if (!error_stack_is_empty(error_stack)) {
        game_destroy(case_run.game);
        case_run.game = NULL;
      }
      error_stack_destroy(error_stack);
      continue;
    }
    if (case_run.game == NULL || game_over(case_run.game)) {
      continue;
    }
    value = get_case_value(line, "move");
    if (value != NULL) {
      check_case_move(&case_run, value, true);
      continue;
    }
    value = get_case_value(line, "error");
    if (value != NULL) {
      check_case_move(&case_run, value, false);
    }
  }
  printf("cases: %d moves judged, %d of them phonies\n", case_run.num_moves,
         case_run.num_phonies);
  assert(case_run.num_moves >= JUDGE_MIN_CASE_MOVES &&
         case_run.num_phonies > 0);
  free(bingo_bonus);
  free(case_run.variant);
  game_destroy(case_run.game);
  string_splitter_destroy(lines);
  end_run(&if_only_run);
  end_run(&lonify_run);
}

// ---------------------------------------------------------------------------

// The turns without flips and swaps, for which there has been a generator all
// along, to see that every comparison is right.
static void check_without_flips(int num_games, bool is_quick) {
  const JudgeSetup setups[] = {
      {.variant = "classic",
       .lexicon = "CSW21",
       .words_lexicon = "CSW21",
       .uses_wmp = true,
       .more_settings = "",
       .num_games = num_games,
       .max_blanks = 2,
       .is_quick = is_quick},
      {.variant = "wordsmog",
       .lexicon = "CSW21",
       .words_lexicon = "CSW21",
       .uses_wmp = true,
       .more_settings = "",
       .num_games = num_games,
       .max_blanks = 2,
       .is_quick = is_quick},
  };
  const int num_setups = (int)(sizeof(setups) / sizeof(setups[0]));
  for (int setup_idx = 0; setup_idx < num_setups; setup_idx++) {
    run_setup(&setups[setup_idx]);
  }
}

static void run_setups(int num_games, uint64_t seed, bool checks_judge,
                       bool is_quick) {
  const JudgeSetup setups[] = {
      {.variant = "ifonly",
       .lexicon = "CSW21",
       .words_lexicon = "CSW21",
       .uses_wmp = true,
       .more_settings = "",
       .max_blanks = 2},
      {.variant = "ifonly",
       .lexicon = "CSW21",
       .words_lexicon = "CSW21",
       .more_settings = "",
       .max_blanks = 1},
      {.variant = "lonify",
       .lexicon = "CSW21",
       .words_lexicon = "CSW21",
       .uses_wmp = true,
       .more_settings = "",
       .max_blanks = 1},
      {.variant = "lonify",
       .lexicon = "CSW21_alpha",
       .words_lexicon = "CSW21",
       .more_settings = "",
       .max_blanks = 1},
  };
  const int num_setups = (int)(sizeof(setups) / sizeof(setups[0]));
  for (int setup_idx = 0; setup_idx < num_setups; setup_idx++) {
    JudgeSetup setup = setups[setup_idx];
    setup.num_games = num_games;
    setup.seed = seed;
    setup.checks_judge = checks_judge;
    setup.is_quick = is_quick;
    if (is_quick && checks_judge && !setup.uses_wmp) {
      continue;
    }
    run_setup(&setup);
  }
}

static void run_spec(const char *spec) {
  StringSplitter *fields = split_string(spec, ':', false);
  assert(string_splitter_get_number_of_items(fields) == JUDGE_NUM_SPEC_FIELDS);
  const char *lexicon = string_splitter_get_item(fields, 1);
  const char *alpha = strstr(lexicon, "_alpha");
  char *words_lexicon =
      alpha == NULL
          ? string_duplicate(lexicon)
          : get_formatted_string("%.*s", (int)(alpha - lexicon), lexicon);
  const char *variant = string_splitter_get_item(fields, 0);
  const bool checks_judge = has_prefix(JUDGE_SPEC_PREFIX, variant);
  const JudgeSetup setup = {
      .variant = checks_judge ? variant + strlen(JUDGE_SPEC_PREFIX) : variant,
      .checks_judge = checks_judge,
      .lexicon = lexicon,
      .words_lexicon = words_lexicon,
      .uses_wmp = strings_equal(string_splitter_get_item(fields, 2), "true"),
      .num_games = (int)strtol(string_splitter_get_item(fields, 3), NULL, 10),
      .seed = strtoull(string_splitter_get_item(fields, 4), NULL, 10),
      .max_blanks = (int)strtol(string_splitter_get_item(fields, 5), NULL, 10),
      .more_settings = string_splitter_get_item(fields, 6)};
  run_setup(&setup);
  free(words_lexicon);
  string_splitter_destroy(fields);
}

static void check_judge(int num_games, bool is_quick) {
  check_judge_by_hand();
  // The cases are on a board of this size.
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM == DEFAULT_BOARD_DIM) {
    check_cases_file();
  }
  check_without_flips(num_games, is_quick);
  run_setups(num_games, 1, true, is_quick);
}

#endif // MAGPIE_BIG

void test_if_only_oracle(void) {
#ifdef MAGPIE_BIG
  check_judge(0, true);
  run_setups(1, 100, false, true);
#endif
}

void test_if_only_oracle_self(void) {
#ifdef MAGPIE_BIG
  check_judge(5, false);
#endif
}

void test_if_only_oracle_long(void) {
#ifdef MAGPIE_BIG
  run_setups(10, 1000, false, false);
#endif
}

void test_if_only_oracle_spec(const char *spec) {
#ifdef MAGPIE_BIG
  run_spec(spec);
#else
  (void)spec;
#endif
}
