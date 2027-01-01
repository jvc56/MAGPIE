#include "wordmap_movegen_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/game.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/wmp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/wmp_maker.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

// Every play found through a wordmap must be found through the word graph, and
// the other way around. The two share the code that scores and records plays,
// but neither the lookups nor the walk over the board.

enum {
  WORDMAP_MOVEGEN_TEST_PLAYS = 300,
  // A position has too many plays with more blanks to list them for the word
  // graph, which takes seconds. Only the best are compared.
  WORDMAP_MOVEGEN_TEST_MAX_LISTED_BLANKS = 1,
};

static void generate_plays(const Game *game, const WMP *wmp,
                           move_record_t record, MoveList *plays) {
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    player_set_wmp(game_get_player(game, player_idx), wmp);
  }
  move_list_reset(plays);
  const MoveGenArgs args = {
      .game = game,
      .move_list = plays,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves_for_game_override_record_type(&args, record);
}

static void assert_same_plays(const Game *game, const WMP *wmp,
                              move_record_t record, MoveList *wmp_plays,
                              MoveList *kwg_plays) {
  generate_plays(game, wmp, record, wmp_plays);
  generate_plays(game, NULL, record, kwg_plays);
  assert(move_list_get_count(wmp_plays) == move_list_get_count(kwg_plays));
  assert(move_list_get_count(wmp_plays) > 0);
  SortedMoveList *sorted_wmp_plays = sorted_move_list_create(wmp_plays);
  SortedMoveList *sorted_kwg_plays = sorted_move_list_create(kwg_plays);
  assert(sorted_wmp_plays->count == sorted_kwg_plays->count);
  for (int play_idx = 0; play_idx < sorted_wmp_plays->count; play_idx++) {
    // -1 is for plays that are the same.
    assert(compare_moves(sorted_wmp_plays->moves[play_idx],
                         sorted_kwg_plays->moves[play_idx],
                         /*allow_duplicates=*/true) == -1);
  }
  sorted_move_list_destroy(sorted_kwg_plays);
  sorted_move_list_destroy(sorted_wmp_plays);
}

// Gives the player on turn a random rack with num_blanks blanks. Returns false
// if the tiles left can't make one.
static bool draw_rack_with_blanks(const Game *game, int num_blanks) {
  const int player_idx = game_get_player_on_turn_index(game);
  return_rack_to_bag(game, player_idx);
  Bag *bag = game_get_bag(game);
  Rack *rack = player_get_rack(game_get_player(game, player_idx));
  if (bag_get_letter(bag, BLANK_MACHINE_LETTER) < num_blanks ||
      bag_get_letters(bag) - bag_get_letter(bag, BLANK_MACHINE_LETTER) <
          RACK_SIZE - num_blanks) {
    draw_to_full_rack(game, player_idx);
    return false;
  }
  for (int blank_idx = 0; blank_idx < num_blanks; blank_idx++) {
    bag_draw_letter(bag, BLANK_MACHINE_LETTER, player_idx);
    rack_add_letter(rack, BLANK_MACHINE_LETTER);
  }
  while (rack_get_total_letters(rack) < RACK_SIZE) {
    const MachineLetter ml = bag_draw_random_letter(bag, player_idx);
    if (ml == BLANK_MACHINE_LETTER) {
      bag_add_letter(bag, ml, player_idx);
    } else {
      rack_add_letter(rack, ml);
    }
  }
  return true;
}

// Plays num_games games, comparing plays at each turn for the rack dealt and,
// at every blank_period-th turn, for racks with each number of blanks.
static void compare_plays_over_games(const char *settings, int num_games,
                                     int blank_period) {
  Config *config = config_create_or_die(settings);
  const LetterDistribution *ld = config_get_ld(config);
  Game *game = config_game_create(config);
  WMP *wmp = make_wmp_from_kwg(player_get_kwg(game_get_player(game, 0)), ld, 0);
  MoveList *wmp_plays = move_list_create(WORDMAP_MOVEGEN_TEST_PLAYS);
  MoveList *kwg_plays = move_list_create(WORDMAP_MOVEGEN_TEST_PLAYS);
  MoveList *best_play = move_list_create(1);
  const int max_blanks = ld_get_dist(ld, BLANK_MACHINE_LETTER);
  int num_turns = 0;
  int num_full_blank_racks = 0;
  for (int game_idx = 0; game_idx < num_games; game_idx++) {
    game_reset(game);
    game_seed(game, (uint64_t)game_idx);
    draw_starting_racks(game);
    while (!game_over(game)) {
      const Rack *rack = player_get_rack(
          game_get_player(game, game_get_player_on_turn_index(game)));
      if (rack_get_letter(rack, BLANK_MACHINE_LETTER) <=
          WORDMAP_MOVEGEN_TEST_MAX_LISTED_BLANKS) {
        assert_same_plays(game, wmp, MOVE_RECORD_ALL, wmp_plays, kwg_plays);
      }
      assert_same_plays(game, wmp, MOVE_RECORD_BEST, wmp_plays, kwg_plays);
      if (num_turns % blank_period == 0) {
        Game *blank_game = game_duplicate(game);
        for (int num_blanks = 0; num_blanks <= max_blanks; num_blanks++) {
          if (!draw_rack_with_blanks(blank_game, num_blanks)) {
            continue;
          }
          num_full_blank_racks += num_blanks == max_blanks;
          if (num_blanks <= WORDMAP_MOVEGEN_TEST_MAX_LISTED_BLANKS) {
            assert_same_plays(blank_game, wmp, MOVE_RECORD_ALL, wmp_plays,
                              kwg_plays);
          }
          assert_same_plays(blank_game, wmp, MOVE_RECORD_BEST, wmp_plays,
                            kwg_plays);
        }
        game_destroy(blank_game);
      }
      num_turns++;
      play_move(get_top_equity_move(game, best_play), game, NULL);
    }
  }
  assert(num_full_blank_racks > 0);
  move_list_destroy(best_play);
  move_list_destroy(kwg_plays);
  move_list_destroy(wmp_plays);
  game_destroy(game);
  wmp_destroy(wmp);
  config_destroy(config);
}

void test_wordmap_movegen(void) {
  // NOLINTNEXTLINE(misc-redundant-expression)
  const bool is_default_board = BOARD_DIM == DEFAULT_BOARD_DIM;
#ifdef MAGPIE_BIG
  // The larger board's sets of tiles have four blanks, and its positions take
  // the word graph longer.
  const int num_games = is_default_board ? 6 : 2;
  const int blank_period = is_default_board ? 5 : 12;
  compare_plays_over_games("set -lex CSW21 -wmp false", num_games,
                           blank_period);
  compare_plays_over_games("set -lex OSPS49 -wmp false", num_games,
                           blank_period);
#else
  if (is_default_board) {
    compare_plays_over_games("set -lex CSW21 -wmp false", 6, 5);
  }
#endif
}
