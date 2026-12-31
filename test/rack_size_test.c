#include "rack_size_test.h"

#include "../src/def/bit_rack_defs.h"
#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/peg_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/autoplay_solver_settings.h"
#include "../src/ent/bag.h"
#include "../src/ent/bit_rack.h"
#include "../src/ent/board.h"
#include "../src/ent/encoded_rack.h"
#include "../src/ent/endgame_results.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/leave_map.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/autoplay_solvers.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/endgame.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/peg.h"
#include "../src/impl/play_chooser.h"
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

// Tests for the structures that are sized by RACK_SIZE, written so that
// every expectation is derived from RACK_SIZE rather than from 7-tile
// literals. These run at any RACK_SIZE (2 through 8) and any BOARD_DIM, and
// they are what the reduced test suite for a non-default rack size relies
// on. The standard rack_test.c and leave_map_test.c assume DEFAULT_RACK_SIZE.

enum {
  SMALL_MOVE_TEST_SEED = 8,
  // The made-up plays: enough for every letter, blank flag and square to come
  // up in every tile slot many times over.
  SMALL_MOVE_TEST_BOARDS = 40,
  SMALL_MOVE_TEST_PLAYS_PER_BOARD = 5000,
  SMALL_MOVE_TEST_MAX_SCORE = 5000,
  // The generated plays. Two blanks on an open board make most of them.
  SMALL_MOVE_TEST_GAMES = 14,
  SMALL_MOVE_TEST_MAX_TURNS = 14,
  SMALL_MOVE_TEST_LIST_CAPACITY = 500000,
};

// BIT_RACK_COMBINATION_OFFSETS must be the prefix sums of C(RACK_SIZE, k)
// for k in [0, RACK_SIZE], ending exactly at 1 << RACK_SIZE. This is the part
// of the build that is actually conditional on RACK_SIZE, and it is what would
// have caught the broken 4/5/6/8 branches (jvc56/MAGPIE#659).
static void test_rack_size_combination_offsets(void) {
  static const uint8_t offsets[] = {BIT_RACK_COMBINATION_OFFSETS};
  assert(sizeof(offsets) / sizeof(offsets[0]) == RACK_SIZE + 1);
  int expected_offset = 0;
  int binomial = 1;
  for (int size = 0; size <= RACK_SIZE; size++) {
    assert(offsets[size] == expected_offset);
    expected_offset += binomial;
    binomial = binomial * (RACK_SIZE - size) / (size + 1);
  }
  assert(expected_offset == (1 << RACK_SIZE));
}

// Fills the rack with `size` tiles: distinct letters A, B, C, ... when
// `repeat_ml` is 0, otherwise `size` copies of `repeat_ml`.
static void fill_rack(Rack *rack, int size, MachineLetter repeat_ml) {
  rack_reset(rack);
  for (int tile_idx = 0; tile_idx < size; tile_idx++) {
    const MachineLetter ml =
        repeat_ml != 0 ? repeat_ml : (MachineLetter)(tile_idx + 1);
    rack_add_letter(rack, ml);
  }
}

static void test_rack_size_bit_rack_counts(const LetterDistribution *ld,
                                           Rack *rack) {
  const int ld_size = ld_get_size(ld);
  // A full rack whose letters repeat with period 3, so several counts are
  // above one, plus a blank.
  rack_reset(rack);
  for (int tile_idx = 0; tile_idx < RACK_SIZE; tile_idx++) {
    rack_add_letter(rack, tile_idx == 0 ? BLANK_MACHINE_LETTER
                                        : (MachineLetter)(1 + (tile_idx % 3)));
  }
  assert(rack_get_total_letters(rack) == RACK_SIZE);
  const BitRack bit_rack = bit_rack_create_from_rack(ld, rack);
  for (int ml = 0; ml < ld_size; ml++) {
    assert(rack_get_letter(rack, ml) ==
           (int8_t)bit_rack_get_letter(&bit_rack, ml));
  }
}

static void assert_encode_decode(const Rack *rack, Rack *decoded) {
  EncodedRack encoded_rack;
  rack_encode(rack, &encoded_rack);
  rack_decode(&encoded_rack, decoded);
  assert(racks_are_equal(rack, decoded));
}

// Every size from empty to full, for the shapes that stress the encoding
// differently: many distinct letters (one slot each), one letter repeated
// (a count that needs all of BITS_PER_COUNT), the highest machine letter,
// and blanks.
static void test_rack_size_encoded_rack(Rack *rack, Rack *decoded) {
  const MachineLetter z_ml = 26;
  for (int size = 0; size <= RACK_SIZE; size++) {
    fill_rack(rack, size, 0);
    assert_encode_decode(rack, decoded);
    fill_rack(rack, size, 1);
    assert_encode_decode(rack, decoded);
    fill_rack(rack, size, z_ml);
    assert_encode_decode(rack, decoded);
    // fill_rack treats 0 as "distinct", so add the blanks directly.
    rack_reset(rack);
    for (int tile_idx = 0; tile_idx < size; tile_idx++) {
      rack_add_letter(rack, BLANK_MACHINE_LETTER);
    }
    assert_encode_decode(rack, decoded);
  }
  // Mixed: blanks, a repeated low letter, and Z, totalling exactly RACK_SIZE.
  rack_reset(rack);
  for (int tile_idx = 0; tile_idx < RACK_SIZE; tile_idx++) {
    MachineLetter ml = 1;
    if (tile_idx == 0) {
      ml = BLANK_MACHINE_LETTER;
    } else if (tile_idx == RACK_SIZE - 1) {
      ml = z_ml;
    }
    rack_add_letter(rack, ml);
  }
  assert_encode_decode(rack, decoded);
}

// LeaveMap assigns each distinct letter a contiguous block of bits in
// ascending machine-letter order. Taking a letter clears the highest set bit
// of its block; adding it back sets the lowest clear one. A full rack of
// RACK_SIZE tiles therefore starts at index (1 << RACK_SIZE) - 1.
static void test_rack_size_leave_map(Rack *rack, LeaveMap *leave_map) {
  const int full_index = (1 << RACK_SIZE) - 1;

  // (a) RACK_SIZE distinct letters: letter at position p owns bit p.
  fill_rack(rack, RACK_SIZE, 0);
  leave_map_init(rack, leave_map);
  assert(leave_map_get_current_index(leave_map) == full_index);
  for (int pos = 0; pos < RACK_SIZE; pos++) {
    const MachineLetter ml = (MachineLetter)(pos + 1);
    leave_map_take_letter_and_update_current_index(leave_map, rack, ml);
    assert(leave_map_get_current_index(leave_map) ==
           (full_index & ~(1 << pos)));
    leave_map_set_current_value(leave_map, int_to_equity(100 + pos));
    leave_map_add_letter_and_update_current_index(leave_map, rack, ml);
    assert(leave_map_get_current_index(leave_map) == full_index);
  }
  // Values stored at each one-tile-removed index read back unchanged.
  for (int pos = 0; pos < RACK_SIZE; pos++) {
    const MachineLetter ml = (MachineLetter)(pos + 1);
    leave_map_take_letter_and_update_current_index(leave_map, rack, ml);
    assert(leave_map_get_current_value(leave_map) == int_to_equity(100 + pos));
    leave_map_add_letter_and_update_current_index(leave_map, rack, ml);
  }

  // (b) RACK_SIZE copies of one letter: one block of RACK_SIZE bits. Taking
  // k copies leaves index (1 << (RACK_SIZE - k)) - 1, down to 0 for the empty
  // leave; adding them back walks the same indices in reverse.
  const MachineLetter a_ml = 1;
  fill_rack(rack, RACK_SIZE, a_ml);
  leave_map_init(rack, leave_map);
  assert(leave_map_get_current_index(leave_map) == full_index);
  leave_map_set_current_value(leave_map, int_to_equity(1000));
  for (int taken = 1; taken <= RACK_SIZE; taken++) {
    leave_map_take_letter_and_update_current_index(leave_map, rack, a_ml);
    const int expected_index = (1 << (RACK_SIZE - taken)) - 1;
    assert(leave_map_get_current_index(leave_map) == expected_index);
    leave_map_set_current_value(leave_map, int_to_equity(1000 + taken));
  }
  assert(leave_map_get_current_index(leave_map) == 0);
  for (int taken = RACK_SIZE - 1; taken >= 0; taken--) {
    leave_map_add_letter_and_update_current_index(leave_map, rack, a_ml);
    assert(leave_map_get_current_index(leave_map) ==
           (1 << (RACK_SIZE - taken)) - 1);
    assert(leave_map_get_current_value(leave_map) ==
           int_to_equity(1000 + taken));
  }
  assert(leave_map_get_current_index(leave_map) == full_index);
}

// ---------------------------------------------------------------------------
// CGP loading. A CGP is where a RACK_SIZE-tile rack first enters the engine
// from the outside, so this is the integration check: racks of exactly
// RACK_SIZE tiles load, the loaded racks and the bag are right, the CGP
// round-trips, and move generation runs on the loaded position with every
// move bounded by RACK_SIZE. A rack of one tile more is refused.
// ---------------------------------------------------------------------------

enum {
  RACK_SIZE_CGP_BUFFER = 512,
  RACK_SIZE_RACK_BUFFER = 32,
  RACK_SIZE_NUM_GAMES = 40,
};

// Writes `count` copies of `letters` cycled from the front, so "ABCDEFGH"
// with count 3 is "ABC" and "E" with count 3 is "EEE". Inputs are already in
// machine-letter order, so the result matches what game_get_cgp writes back.
static void make_rack_string(char *out, size_t cap, const char *letters,
                             int count) {
  const size_t len = strlen(letters);
  assert((size_t)count < cap);
  for (int i = 0; i < count; i++) {
    out[i] = letters[len == 1 ? 0 : (size_t)i % len];
  }
  out[count] = '\0';
}

// An empty BOARD_DIM x BOARD_DIM board, the two racks, no score, no zeros.
static void build_cgp(char *out, size_t cap, const char *rack1,
                      const char *rack2) {
  int offset = 0;
  for (int row = 0; row < BOARD_DIM; row++) {
    offset += snprintf(out + offset, cap - (size_t)offset, "%s%d",
                       row == 0 ? "" : "/", BOARD_DIM);
  }
  (void)snprintf(out + offset, cap - (size_t)offset, " %s/%s 0/0 0", rack1,
                 rack2);
}

// Loads the racks into `game`, checks their sizes, then writes the position
// back out with game_get_cgp and loads that into `reloaded`. The racks must
// come through structurally equal. Comparing racks rather than strings keeps
// this independent of serialization details such as where blanks are
// written (the CGP writer puts them after the letters).
static void load_cgp_and_check_racks(Game *game, Game *reloaded,
                                     const char *rack1, const char *rack2) {
  char cgp[RACK_SIZE_CGP_BUFFER];
  build_cgp(cgp, sizeof(cgp), rack1, rack2);
  load_cgp_or_die(game, cgp);

  assert(rack_get_total_letters(player_get_rack(game_get_player(game, 0))) ==
         (int)strlen(rack1));
  assert(rack_get_total_letters(player_get_rack(game_get_player(game, 1))) ==
         (int)strlen(rack2));

  char *written = game_get_cgp(game, false);
  load_cgp_or_die(reloaded, written);
  free(written);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    assert(racks_are_equal(
        player_get_rack(game_get_player(game, player_idx)),
        player_get_rack(game_get_player(reloaded, player_idx))));
  }
}

static void assert_moves_bounded_by_rack_size(Game *game) {
  MoveList *move_list = move_list_create(50);
  const MoveGenArgs args = {
      .game = game,
      .move_list = move_list,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves_for_game(&args);
  assert(move_list_get_count(move_list) > 0);
  SortedMoveList *sorted = sorted_move_list_create(move_list);
  bool saw_tile_placement = false;
  for (int move_idx = 0; move_idx < sorted->count; move_idx++) {
    const Move *move = sorted->moves[move_idx];
    assert(move_get_tiles_played(move) >= 0);
    assert(move_get_tiles_played(move) <= RACK_SIZE);
    if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      saw_tile_placement = true;
    }
  }
  assert(saw_tile_placement);
  sorted_move_list_destroy(sorted);
  move_list_destroy(move_list);
}

static void test_rack_size_cgp(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 score -s2 score -r1 all -r2 all -numplays 50");
  Game *game = config_game_create(config);
  Game *reloaded = config_game_create(config);
  const Bag *bag = game_get_bag(game);
  char rack1[RACK_SIZE_RACK_BUFFER];
  char rack2[RACK_SIZE_RACK_BUFFER];

  // Empty racks: establishes the full bag size without hard-coding it.
  load_cgp_and_check_racks(game, reloaded, "", "");
  const int full_bag = bag_get_letters(bag);
  assert(full_bag > 2 * RACK_SIZE);

  // Full racks of RACK_SIZE distinct letters, disjoint between the players.
  make_rack_string(rack1, sizeof(rack1), "ABCDEFGH", RACK_SIZE);
  make_rack_string(rack2, sizeof(rack2), "IJKLMNOP", RACK_SIZE);
  load_cgp_and_check_racks(game, reloaded, rack1, rack2);
  assert(bag_get_letters(bag) == full_bag - 2 * RACK_SIZE);
  assert_moves_bounded_by_rack_size(game);

  // Full racks of one repeated letter (E and A both have more than 8 tiles).
  make_rack_string(rack1, sizeof(rack1), "E", RACK_SIZE);
  make_rack_string(rack2, sizeof(rack2), "A", RACK_SIZE);
  load_cgp_and_check_racks(game, reloaded, rack1, rack2);
  assert(bag_get_letters(bag) == full_bag - 2 * RACK_SIZE);

  // Both blanks plus letters on one side; "?" sorts first, so this is still
  // in the order game_get_cgp writes.
  rack1[0] = '?';
  rack1[1] = '?';
  make_rack_string(rack1 + 2, sizeof(rack1) - 2, "ABCDEF", RACK_SIZE - 2);
  make_rack_string(rack2, sizeof(rack2), "IJKLMNOP", RACK_SIZE);
  load_cgp_and_check_racks(game, reloaded, rack1, rack2);
  assert(bag_get_letters(bag) == full_bag - 2 * RACK_SIZE);
  assert_moves_bounded_by_rack_size(game);

  // One tile short of full on both sides.
  make_rack_string(rack1, sizeof(rack1), "ABCDEFGH", RACK_SIZE - 1);
  make_rack_string(rack2, sizeof(rack2), "IJKLMNOP", RACK_SIZE - 1);
  load_cgp_and_check_racks(game, reloaded, rack1, rack2);
  assert(bag_get_letters(bag) == full_bag - 2 * (RACK_SIZE - 1));

  // One tile too many.
  char cgp[RACK_SIZE_CGP_BUFFER];
  make_rack_string(rack1, sizeof(rack1), "E", RACK_SIZE + 1);
  build_cgp(cgp, sizeof(cgp), rack1, "");
  ErrorStack *error_stack = error_stack_create();
  game_load_cgp(game, cgp, error_stack);
  assert(error_stack_top(error_stack) ==
         ERROR_STATUS_CGP_PARSE_RACK_TOO_MANY_LETTERS);
  error_stack_destroy(error_stack);

  game_destroy(reloaded);
  game_destroy(game);
  config_destroy(config);
}

// The best play found through the WMP, whose tables are sized by RACK_SIZE,
// must be the one found through the word graph at every turn of these games.
static void test_rack_size_wmp_matches_kwg(void) {
  Config *wmp_config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 best -r2 best "
      "-numplays 1");
  Config *kwg_config = config_create_or_die(
      "set -lex CSW21 -wmp false -s1 equity -s2 equity -r1 best -r2 best "
      "-numplays 1");
  Game *wmp_game = config_game_create(wmp_config);
  Game *kwg_game = config_game_create(kwg_config);
  assert(player_get_wmp(game_get_player(wmp_game, 0)) != NULL);
  assert(player_get_wmp(game_get_player(kwg_game, 0)) == NULL);
  MoveList *wmp_moves = move_list_create(1);
  MoveList *kwg_moves = move_list_create(1);
  int num_full_rack_plays = 0;
  for (int game_idx = 0; game_idx < RACK_SIZE_NUM_GAMES; game_idx++) {
    game_reset(wmp_game);
    game_reset(kwg_game);
    game_seed(wmp_game, (uint64_t)game_idx);
    game_seed(kwg_game, (uint64_t)game_idx);
    draw_starting_racks(wmp_game);
    draw_starting_racks(kwg_game);
    while (!game_over(wmp_game)) {
      const Move *wmp_move = get_top_equity_move(wmp_game, wmp_moves);
      const Move *kwg_move = get_top_equity_move(kwg_game, kwg_moves);
      assert(compare_moves(wmp_move, kwg_move, /*allow_duplicates=*/true) ==
             -1);
      if (move_get_type(wmp_move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
          move_get_tiles_played(wmp_move) == RACK_SIZE) {
        num_full_rack_plays++;
      }
      play_move(wmp_move, wmp_game, NULL);
      play_move(kwg_move, kwg_game, NULL);
    }
    assert(game_over(kwg_game));
  }
  // The largest subrack is the one a wrong table size would lose.
  assert(num_full_rack_plays > 0);
  move_list_destroy(kwg_moves);
  move_list_destroy(wmp_moves);
  game_destroy(kwg_game);
  game_destroy(wmp_game);
  config_destroy(kwg_config);
  config_destroy(wmp_config);
}

// Fails with the position, and the play if `move` is not NULL, unless
// `is_right`.
static void check_small_move(bool is_right, const char *what, const Game *game,
                             const Move *move) {
  if (is_right) {
    return;
  }
  StringBuilder *builder = string_builder_create();
  if (move != NULL) {
    string_builder_add_formatted_string(
        builder, "the play from row %d, column %d, direction %d, of tiles",
        move_get_row_start(move), move_get_col_start(move), move_get_dir(move));
    for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
      string_builder_add_formatted_string(builder, " %d",
                                          move_get_tile(move, tile_idx));
    }
    string_builder_add_string(builder, ", in ");
  }
  char *cgp = game_get_cgp(game, /*write_player_on_turn_first=*/true);
  log_fatal("%s, RACK_SIZE %d, BOARD_DIM %d: %s%s", what, RACK_SIZE, BOARD_DIM,
            string_builder_peek(builder), cgp);
  free(cgp);
  string_builder_destroy(builder);
}

static bool moves_are_the_same(const Move *move, const Move *other) {
  return move_get_type(move) == move_get_type(other) &&
         move_get_score(move) == move_get_score(other) &&
         move_get_dir(move) == move_get_dir(other) &&
         move_get_row_start(move) == move_get_row_start(other) &&
         move_get_col_start(move) == move_get_col_start(other) &&
         move_get_tiles_played(move) == move_get_tiles_played(other) &&
         move_get_tiles_length(move) == move_get_tiles_length(other) &&
         memcmp(move->tiles, other->tiles,
                (size_t)move_get_tiles_length(other) * sizeof(MachineLetter)) ==
             0;
}

// The small move of a tile placement. small_move_set_all takes the move
// generator's coordinates, which are swapped for a vertical play.
static void small_move_from_move(SmallMove *small_move, const Move *move) {
  const bool vertical = board_is_dir_vertical(move_get_dir(move));
  const int row = move_get_row_start(move);
  const int col = move_get_col_start(move);
  small_move_set_all(
      small_move, move->tiles, 0, move_get_tiles_length(move) - 1,
      move_get_score(move), vertical ? col : row, vertical ? row : col,
      move_get_tiles_played(move), vertical, GAME_EVENT_TILE_PLACEMENT_MOVE);
}

// The move, made a small move and back, is the same move, and the accessors
// read its tiles without the board.
static void check_small_move_round_trip(const Move *move, const Game *game) {
  SmallMove small_move;
  small_move_from_move(&small_move, move);
  check_small_move(!small_move_is_pass(&small_move) &&
                       (small_move.tiny_move & INVALID_TINY_MOVE) == 0,
                   "a small move is a pass or invalid", game, move);
  Move decoded;
  small_move_to_move(&decoded, &small_move, game_get_board(game));
  check_small_move(moves_are_the_same(&decoded, move),
                   "a small move gives back another play", game, move);
  check_small_move(small_move_get_tiles_played(&small_move) ==
                           move_get_tiles_played(move) &&
                       small_move_get_play_length(&small_move) ==
                           move_get_tiles_length(move),
                   "a small move has another size", game, move);
  int tile_idx = 0;
  for (int square_idx = 0; square_idx < move_get_tiles_length(move);
       square_idx++) {
    const MachineLetter tile = move_get_tile(move, square_idx);
    if (tile == PLAYED_THROUGH_MARKER) {
      continue;
    }
    check_small_move(small_move_get_tile(&small_move, tile_idx) ==
                             get_unblanked_machine_letter(tile) &&
                         small_move_tile_is_blank(&small_move, tile_idx) ==
                             get_is_blanked(tile),
                     "a small move has another tile", game, move);
    tile_idx++;
  }
  check_small_move(tile_idx == move_get_tiles_played(move) &&
                       (tile_idx >= SMALL_MOVE_MAX_TILES ||
                        small_move_get_tile(&small_move, tile_idx) == 0),
                   "a small move has a tile too many", game, move);
}

// Plays of random letters, not words, through a board of random letters: up to
// RACK_SIZE tiles, any of them blanks, from and to any square, both ways, and
// every letter a small move holds.
static void test_rack_size_small_move_encoding(Game *game, XoshiroPRNG *prng) {
  int max_letter = SMALL_MOVE_MAX_LETTER;
  // cppcheck-suppress knownConditionTrueFalse
  if (max_letter >= MAX_ALPHABET_SIZE) {
    max_letter = MAX_ALPHABET_SIZE - 1;
  }
  Board *board = game_get_board(game);
  // The letters seen in the last slot of a play of the whole rack.
  uint64_t last_slot_letters = 0;
  int num_all_blank_racks = 0;
  for (int board_idx = 0; board_idx < SMALL_MOVE_TEST_BOARDS; board_idx++) {
    game_reset(game);
    // From an empty board to one half full.
    for (int row = 0; row < BOARD_DIM; row++) {
      for (int col = 0; col < BOARD_DIM; col++) {
        if (prng_get_random_number(prng, UINT64_C(2) * SMALL_MOVE_TEST_BOARDS) <
            (uint64_t)board_idx) {
          board_set_letter(
              board, row, col,
              (MachineLetter)(1 + prng_get_random_number(prng, max_letter)));
        }
      }
    }
    for (int play_idx = 0; play_idx < SMALL_MOVE_TEST_PLAYS_PER_BOARD;
         play_idx++) {
      const bool vertical = prng_get_random_number(prng, 2) == 1;
      const int line = (int)prng_get_random_number(prng, BOARD_DIM);
      const int start = (int)prng_get_random_number(prng, BOARD_DIM);
      const int max_tiles = 1 + (int)prng_get_random_number(prng, RACK_SIZE);
      // One play in four is all blanks.
      const bool all_blanks = prng_get_random_number(prng, 4) == 0;
      Move move;
      memset(&move, 0, sizeof(move));
      int tiles_played = 0;
      int length = 0;
      // The play ends before the first empty square it has no tile for.
      while (start + length < BOARD_DIM) {
        const int row = vertical ? start + length : line;
        const int col = vertical ? line : start + length;
        if (board_is_empty(board, row, col)) {
          if (tiles_played == max_tiles) {
            break;
          }
          MachineLetter tile =
              (MachineLetter)(1 + prng_get_random_number(prng, max_letter));
          if (all_blanks || prng_get_random_number(prng, 3) == 0) {
            tile = get_blanked_machine_letter(tile);
          }
          move.tiles[length] = tile;
          tiles_played++;
        }
        length++;
      }
      if (tiles_played == 0) {
        continue;
      }
      move.move_type = GAME_EVENT_TILE_PLACEMENT_MOVE;
      move.score = int_to_equity(
          (int)prng_get_random_number(prng, SMALL_MOVE_TEST_MAX_SCORE));
      move.dir =
          vertical ? BOARD_VERTICAL_DIRECTION : BOARD_HORIZONTAL_DIRECTION;
      move.row_start = (uint8_t)(vertical ? start : line);
      move.col_start = (uint8_t)(vertical ? line : start);
      move.tiles_played = (uint8_t)tiles_played;
      move.tiles_length = (uint8_t)length;
      check_small_move_round_trip(&move, game);
      if (tiles_played == RACK_SIZE) {
        num_all_blank_racks += all_blanks;
        for (int square_idx = length - 1; square_idx >= 0; square_idx--) {
          const MachineLetter tile = move.tiles[square_idx];
          if (tile != PLAYED_THROUGH_MARKER) {
            last_slot_letters |= UINT64_C(1)
                                 << get_unblanked_machine_letter(tile);
            break;
          }
        }
      }
    }
  }
  assert(last_slot_letters == ((UINT64_C(1) << max_letter) - 1) << 1);
  assert(num_all_blank_racks > 0);
}

// Orders tile placements by where they are and then by their tiles, so that
// only equal plays compare equal.
static int compare_moves_by_placement(const void *left, const void *right) {
  const Move *left_move = (const Move *)left;
  const Move *right_move = (const Move *)right;
  const int left_fields[] = {left_move->dir, left_move->row_start,
                             left_move->col_start, left_move->tiles_length};
  const int right_fields[] = {right_move->dir, right_move->row_start,
                              right_move->col_start, right_move->tiles_length};
  for (size_t field_idx = 0;
       field_idx < sizeof(left_fields) / sizeof(left_fields[0]); field_idx++) {
    if (left_fields[field_idx] != right_fields[field_idx]) {
      return left_fields[field_idx] < right_fields[field_idx] ? -1 : 1;
    }
  }
  return memcmp(left_move->tiles, right_move->tiles,
                (size_t)left_move->tiles_length * sizeof(MachineLetter));
}

static int compare_uint64(const void *left, const void *right) {
  const uint64_t left_value = *(const uint64_t *)left;
  const uint64_t right_value = *(const uint64_t *)right;
  if (left_value == right_value) {
    return 0;
  }
  return left_value < right_value ? -1 : 1;
}

typedef struct SmallMoveTestCounts {
  // Plays of the whole rack, by direction and by whether a blank is in them.
  int whole_rack[2][2];
  int one_tile;
} SmallMoveTestCounts;

// The small moves generated in the position are the moves generated there, one
// for one, and no two have the same code.
static void check_generated_small_moves(const Game *game, MoveList *moves,
                                        MoveList *small_moves,
                                        SmallMoveTestCounts *counts) {
  const Board *board = game_get_board(game);
  MoveGenArgs args = {
      .game = game,
      .move_list = moves,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_SCORE,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&args);
  args.move_list = small_moves;
  args.move_record_type = MOVE_RECORD_ALL_SMALL;
  generate_moves(&args);

  const int num_moves = move_list_get_count(moves);
  assert(num_moves < SMALL_MOVE_TEST_LIST_CAPACITY);
  // Moves includes the pass and the exchanges, which small moves leave out,
  // but for the pass at the end.
  Move *placements = malloc_or_die((size_t)num_moves * sizeof(Move));
  int num_placements = 0;
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *move = move_list_get_move(moves, move_idx);
    if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      placements[num_placements++] = *move;
    }
  }
  const int num_small_moves = small_moves->count - 1;
  check_small_move(
      small_move_is_pass(small_moves->small_moves[num_small_moves]) &&
          num_small_moves == num_placements,
      "not as many small moves as plays", game, NULL);
  if (num_placements == 0) {
    free(placements);
    return;
  }

  Move *decoded = malloc_or_die((size_t)num_small_moves * sizeof(Move));
  uint64_t *codes = malloc_or_die((size_t)num_small_moves * sizeof(uint64_t));
  for (int move_idx = 0; move_idx < num_small_moves; move_idx++) {
    const SmallMove *small_move = small_moves->small_moves[move_idx];
    codes[move_idx] = small_move->tiny_move;
    small_move_to_move(&decoded[move_idx], small_move, board);
    check_small_move_round_trip(&decoded[move_idx], game);
    SmallMove encoded;
    small_move_from_move(&encoded, &decoded[move_idx]);
    check_small_move(encoded.tiny_move == small_move->tiny_move,
                     "a small move has two codes", game, &decoded[move_idx]);
  }
  qsort(codes, (size_t)num_small_moves, sizeof(uint64_t), compare_uint64);
  for (int move_idx = 1; move_idx < num_small_moves; move_idx++) {
    check_small_move(codes[move_idx] != codes[move_idx - 1],
                     "two plays have one code", game, NULL);
  }
  qsort(placements, (size_t)num_placements, sizeof(Move),
        compare_moves_by_placement);
  qsort(decoded, (size_t)num_small_moves, sizeof(Move),
        compare_moves_by_placement);
  for (int move_idx = 0; move_idx < num_small_moves; move_idx++) {
    const Move *move = &decoded[move_idx];
    check_small_move(moves_are_the_same(move, &placements[move_idx]),
                     "a small move is not among the plays", game, move);
    const int tiles_played = move_get_tiles_played(move);
    counts->one_tile += tiles_played == 1;
    if (tiles_played == RACK_SIZE) {
      bool has_blank = false;
      for (int square_idx = 0; square_idx < move_get_tiles_length(move);
           square_idx++) {
        has_blank |= get_is_blanked(move_get_tile(move, square_idx));
      }
      counts
          ->whole_rack[board_is_dir_vertical(move_get_dir(move))][has_blank]++;
    }
  }
  free(codes);
  free(decoded);
  free(placements);
}

// Gives the player on turn a full rack with `num_blanks` blanks, if the bag has
// them.
static void redraw_rack_with_blanks(const Game *game, int num_blanks) {
  const int player_index = game_get_player_on_turn_index(game);
  return_rack_to_bag(game, player_index);
  Rack *rack = player_get_rack(game_get_player(game, player_index));
  for (int blank_idx = 0; blank_idx < num_blanks; blank_idx++) {
    if (bag_draw_letter(game_get_bag(game), BLANK_MACHINE_LETTER,
                        game_get_player_draw_index(game, player_index))) {
      rack_add_letter(rack, BLANK_MACHINE_LETTER);
    }
  }
  draw_to_full_rack(game, player_index);
}

// Games of random plays, for boards and racks no good player would meet, with
// every play of every position made a small move.
static void check_small_moves_in_random_games(Game *game, XoshiroPRNG *prng) {
  MoveList *moves = move_list_create(SMALL_MOVE_TEST_LIST_CAPACITY);
  MoveList *small_moves = move_list_create_small(1);
  SmallMoveTestCounts counts;
  memset(&counts, 0, sizeof(counts));
  for (int game_idx = 0; game_idx < SMALL_MOVE_TEST_GAMES; game_idx++) {
    game_reset(game);
    game_seed(game, SMALL_MOVE_TEST_SEED + (uint64_t)game_idx);
    draw_starting_racks(game);
    for (int turn_idx = 0; turn_idx < SMALL_MOVE_TEST_MAX_TURNS; turn_idx++) {
      if (game_over(game)) {
        break;
      }
      // No blank, one, or once a game two.
      redraw_rack_with_blanks(game, turn_idx == game_idx ? 2 : turn_idx % 2);
      check_generated_small_moves(game, moves, small_moves, &counts);
      const SmallMove *played = small_moves->small_moves[prng_get_random_number(
          prng, (uint64_t)small_moves->count)];
      Move move;
      small_move_to_move(&move, played, game_get_board(game));
      play_move(&move, game, NULL);
    }
  }
  assert(counts.one_tile > 0);
  for (int idx = 0; idx < 2; idx++) {
    // In either direction, and with or without a blank.
    assert(counts.whole_rack[idx][0] + counts.whole_rack[idx][1] > 0);
    assert(counts.whole_rack[0][idx] + counts.whole_rack[1][idx] > 0);
  }
  small_move_list_destroy(small_moves);
  move_list_destroy(moves);
}

// The endgame solver keeps its moves as small moves (see SmallMove), whose
// layout depends on RACK_SIZE. English has 26 letters and Polish 32, the most
// that fit with a RACK_SIZE of 8.
void test_rack_size_small_moves(void) {
  XoshiroPRNG *prng = prng_create(SMALL_MOVE_TEST_SEED);
  static const char *const lexicon_commands[] = {
      "set -lex CSW21 -wmp false -s1 score -s2 score -r1 all -r2 all",
      "set -lex OSPS49 -wmp false -s1 score -s2 score -r1 all -r2 all"};
  for (int lexicon_idx = 0; lexicon_idx < 2; lexicon_idx++) {
    Config *config = config_create_or_die(lexicon_commands[lexicon_idx]);
    Game *game = config_game_create(config);
    const int max_letter = ld_get_size(game_get_ld(game)) - 1;
    assert(max_letter == (lexicon_idx == 0 ? 26 : 32));
    assert(max_letter <= SMALL_MOVE_MAX_LETTER);
    assert(endgame_supports_racks(game));
    if (lexicon_idx == 0) {
      test_rack_size_small_move_encoding(game, prng);
    }
    check_small_moves_in_random_games(game, prng);
    game_destroy(game);
    config_destroy(config);
  }
  prng_destroy(prng);
}

// An empty-bag position whose players hold 12 tiles, ADEMNOOQRTTT.
#define RACK_SIZE_ENDGAME_BOARD                                                \
  "7P7/5F1I7/4YU1N7/3GUNKY7/4G5C4/3ZA5L4/3A1TIPULAS3/3BLINI2VOTED/"            \
  "3A1EF1A1I4/3I1DOWNIEST2/2JOL2HO1ROE1A/2ENe2ID2BRIG/2HEW2REE2M1A/"           \
  "2U4R1X4V/RESCAlES1O4E "

// The chooser's evaluation of the position loaded in `config`.
static play_chooser_eval_t get_solving_chooser_eval(const Config *config) {
  Game *game = game_duplicate(config_get_game(config));
  PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_PEG,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .num_threads = 1,
      .fixed_seconds_per_move = 0.2,
      .seed = 1,
      .endgame_plies = 2,
  };
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  ErrorStack *error_stack = error_stack_create();
  Move move;
  play_chooser_choose_move(play_chooser, game, &move, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(move_get_tiles_played(&move) <= RACK_SIZE);
  const play_chooser_eval_t eval = play_chooser_get_report(play_chooser)->eval;
  error_stack_destroy(error_stack);
  play_chooser_destroy(play_chooser);
  game_destroy(game);
  return eval;
}

// Whether an autoplay player that solves endgames and one-tile pre-endgames
// solves the position loaded in `config`.
static bool autoplay_player_solves(const Config *config) {
  AutoplaySolverSettings settings;
  autoplay_solver_settings_set_defaults(&settings);
  settings.endgame_plies = 1;
  settings.peg_max_bag = 1;
  return autoplay_solver_applies(&settings, config_get_game(config));
}

// A letter distribution of one letter more than a small move holds, which only
// a RACK_SIZE of 8 makes possible, is refused rather than its letters mixed up.
static void test_rack_size_large_alphabet(const Config *config) {
  LetterDistribution large_ld = *config_get_ld(config);
  large_ld.size = SMALL_MOVE_MAX_LETTER + 2;
  // At smaller rack sizes a small move holds any alphabet.
  // cppcheck-suppress knownConditionTrueFalse
  if (large_ld.size > MAX_ALPHABET_SIZE) {
    return;
  }
  const GameArgs game_args = {
      .players_data = config_get_players_data(config),
      .board_layout = config_get_board_layout(config),
      .ld = &large_ld,
  };
  Game *game = game_create(&game_args);
  while (!bag_is_empty(game_get_bag(game))) {
    bag_draw_random_letter(game_get_bag(game), 0);
  }
  assert(!endgame_supports_racks(game));
  EndgameCtx *endgame_ctx = NULL;
  EndgameResults *results = endgame_results_create();
  ErrorStack *error_stack = error_stack_create();
  const EndgameArgs endgame_args = {.game = game, .plies = 1};
  endgame_solve(&endgame_ctx, &endgame_args, results, error_stack);
  assert(error_stack_top(error_stack) ==
         ERROR_STATUS_ENDGAME_ALPHABET_TOO_LARGE);
  error_stack_destroy(error_stack);
  endgame_results_destroy(results);
  endgame_ctx_destroy(endgame_ctx);
  game_destroy(game);
}

// The endgame solver takes racks of up to RACK_SIZE tiles. The pre-endgame
// solver takes a RACK_SIZE of up to PEG_MAX_RACK_SIZE, and the chooser must do
// without it above that.
static void test_rack_size_solvers(void) {
  // These compare compile-time constants, which can be the same literal.
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (RACK_SIZE < DEFAULT_RACK_SIZE || BOARD_DIM != DEFAULT_BOARD_DIM) {
    // Two such racks can't hold the position's tiles, or its board is another
    // size.
    return;
  }
  Config *config = config_create_or_die(
      "set -lex CSW21 -threads 1 -eplies 2 -s1 equity -s2 equity -r1 all "
      "-r2 all -numplays 1");
  test_rack_size_large_alphabet(config);

  // The last two have a rack of 8 tiles, on turn or not.
  static const char *const endgame_cgps[] = {
      "cgp " RACK_SIZE_ENDGAME_BOARD "ADOQRTT/EMNOT 425/429 0",
      "cgp " RACK_SIZE_ENDGAME_BOARD "ADEOQRTT/MNOT 425/429 0",
      "cgp " RACK_SIZE_ENDGAME_BOARD "MNOT/ADEOQRTT 425/429 0"};
  const int num_cgps = RACK_SIZE == DEFAULT_RACK_SIZE ? 1 : 3;
  for (int cgp_idx = 0; cgp_idx < num_cgps; cgp_idx++) {
    load_and_exec_config_or_die(config, endgame_cgps[cgp_idx]);
    assert(endgame_supports_racks(config_get_game(config)));
    assert_config_exec_status(config, "endgame", ERROR_STATUS_SUCCESS);
    assert(get_solving_chooser_eval(config) == PLAY_CHOOSER_EVAL_ENDGAME);
    const bool is_solved = autoplay_player_solves(config);
    assert(is_solved);
  }

  // With tiles in the bag a rack can be refilled, so it is RACK_SIZE itself
  // that counts. The opponent's rack is unknown and one tile is in the bag.
  const bool peg_is_supported = RACK_SIZE <= PEG_MAX_RACK_SIZE;
  char cgp[RACK_SIZE_CGP_BUFFER];
  char rack[RACK_SIZE_RACK_BUFFER];
  make_rack_string(rack, sizeof(rack), "ADEMNOOQ", 11 - RACK_SIZE);
  (void)snprintf(cgp, sizeof(cgp), "cgp %s%s/ 425/429 0",
                 RACK_SIZE_ENDGAME_BOARD, rack);
  load_and_exec_config_or_die(config, cgp);
  assert(peg_supports_rack_size() == peg_is_supported);
  assert_config_exec_status(config, "peg",
                            peg_is_supported
                                ? ERROR_STATUS_SUCCESS
                                : ERROR_STATUS_PEG_RACK_SIZE_UNSUPPORTED);
  assert(get_solving_chooser_eval(config) ==
         (peg_is_supported ? PLAY_CHOOSER_EVAL_PEG : PLAY_CHOOSER_EVAL_STATIC));

  // Games whose players solve their ends finish, whatever racks they end with.
  load_and_exec_config_or_die(
      config, "autoplay games 6 -seed 3 -r1 best -r2 best -eplies1 1 "
              "-eplies2 1 -pegbag1 1 -pegbag2 1");
  config_destroy(config);
}

// The predicted cost of an inference is read from a table by the tiles a play
// kept, which can be up to RACK_SIZE - 1.
static void test_rack_size_inference_prediction(void) {
  Move move;
  memset(&move, 0, sizeof(move));
  move.move_type = GAME_EVENT_TILE_PLACEMENT_MOVE;
  double previous_seconds = 0.0;
  for (int tiles_kept = 0; tiles_kept < RACK_SIZE; tiles_kept++) {
    move.tiles_played = (uint8_t)(RACK_SIZE - tiles_kept);
    const double seconds = play_chooser_predict_inference_seconds(
        &move, /*bag_letters=*/60, /*num_threads=*/1);
    assert(seconds >= previous_seconds);
    previous_seconds = seconds;
  }
  assert(previous_seconds > 0.0);
}

void test_rack_size(void) {
  test_rack_size_combination_offsets();
  test_rack_size_inference_prediction();

  Config *config = config_create_or_die("set -lex CSW21");
  const LetterDistribution *ld = config_get_ld(config);
  const int ld_size = ld_get_size(ld);
  Rack *rack = rack_create(ld_size);
  Rack *decoded = rack_create(ld_size);
  LeaveMap *leave_map = leave_map_create(ld_size);

  test_rack_size_bit_rack_counts(ld, rack);
  test_rack_size_encoded_rack(rack, decoded);
  test_rack_size_leave_map(rack, leave_map);
  test_rack_size_cgp();
  test_rack_size_wmp_matches_kwg();
  test_rack_size_small_moves();
  test_rack_size_solvers();

  leave_map_destroy(leave_map);
  rack_destroy(decoded);
  rack_destroy(rack);
  config_destroy(config);
}
