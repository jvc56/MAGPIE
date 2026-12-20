#include "bingo_odds_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/board.h"
#include "../src/ent/game.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/impl/bingo_odds.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/str/move_string.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum {
  // The tiles the player on turn cannot see at ANNO51701_AFTER_AND_CGP, all
  // different, so each of the opponent's racks leaves out one of them and
  // the racks are equally likely.
  BINGO_ODDS_TEST_NUM_UNSEEN = 8,
  BINGO_ODDS_TEST_MOVE_CAPACITY = 100000,
  // Every this many plays, the test checks bingo_odds against a movegen.
  BINGO_ODDS_TEST_MOVEGEN_STRIDE = 8,
  // Every this many plays, the test of sampled racks checks a play.
  BINGO_ODDS_TEST_SAMPLED_STRIDE = 128,
};

static const char bingo_odds_test_unseen[] = "?EILMNOR";

// The opponent's bingo probability after play in game by generating every
// play of each rack the opponent can hold.
static double bingo_odds_test_by_movegen(const Game *game, const Move *play,
                                         MoveList *move_list) {
  Game *after = game_duplicate(game);
  game_set_backup_mode(after, BACKUP_MODE_OFF);
  play_move_without_drawing_tiles(play, after);
  Rack *rack = player_get_rack(
      game_get_player(after, game_get_player_on_turn_index(after)));
  const LetterDistribution *ld = game_get_ld(after);
  int bingo_racks = 0;
  for (int left_out = 0; left_out < BINGO_ODDS_TEST_NUM_UNSEEN; left_out++) {
    char rack_string[BINGO_ODDS_TEST_NUM_UNSEEN];
    int length = 0;
    for (int tile_idx = 0; tile_idx < BINGO_ODDS_TEST_NUM_UNSEEN; tile_idx++) {
      if (tile_idx != left_out) {
        rack_string[length++] = bingo_odds_test_unseen[tile_idx];
      }
    }
    rack_string[length] = '\0';
    rack_set_to_string(ld, rack, rack_string);
    const MoveGenArgs gen_args = {
        .game = after,
        .move_list = move_list,
        .move_record_type = MOVE_RECORD_ALL,
        .move_sort_type = MOVE_SORT_SCORE,
        .override_kwg = NULL,
        .eq_margin_movegen = 0,
        .target_equity = EQUITY_MAX_VALUE,
    };
    generate_moves(&gen_args);
    for (int move_idx = 0; move_idx < move_list_get_count(move_list);
         move_idx++) {
      const Move *move = move_list_get_move(move_list, move_idx);
      if (move_get_type(move) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
          move_get_tiles_played(move) == RACK_SIZE) {
        bingo_racks++;
        break;
      }
    }
  }
  game_destroy(after);
  return (double)bingo_racks / BINGO_ODDS_TEST_NUM_UNSEEN;
}

// The opponent's bingo probability after play in game by bingo_odds, which
// is prepared for game, searching the lanes changed.
static double bingo_odds_test_after(const BingoOdds *odds, const Game *game,
                                    const Move *play, const uint64_t changed) {
  Game *after = game_duplicate(game);
  game_set_backup_mode(after, BACKUP_MODE_OFF);
  play_move_without_drawing_tiles(play, after);
  const double probability = bingo_odds_after_play(odds, after, changed);
  game_destroy(after);
  return probability;
}

// At ANNO51701_AFTER_AND_CGP, six of the opponent's eight racks bingo. For
// every play of the player on turn, searching only the lanes the play
// changes finds what searching every lane finds, and no less than the lower
// bound from the lanes it leaves alone; for a sample of them, it matches a
// movegen of each of the opponent's racks.
static void test_bingo_odds_every_play(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = config_create_or_die(
      "set -lex CSW24 -s1 equity -s2 equity -r1 all -r2 all -threads 1 "
      "-savesettings false -hr false");
  Game *game = config_game_create(config);
  load_cgp_or_die(game, ANNO51701_AFTER_AND_CGP);
  BingoOdds *odds = bingo_odds_create();
  assert(bingo_odds_prepare(odds, game));
  assert(within_epsilon(bingo_odds_base(odds), 0.75));

  MoveList *plays = move_list_create(BINGO_ODDS_TEST_MOVE_CAPACITY);
  MoveList *replies = move_list_create(BINGO_ODDS_TEST_MOVE_CAPACITY);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = plays,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  const Board *board = game_get_board(game);
  const LetterDistribution *ld = game_get_ld(game);
  const uint64_t every_lane = ((uint64_t)1 << (BOARD_DIM * 2)) - 1;
  StringBuilder *sb = string_builder_create();
  int num_blocks = 0;
  for (int play_idx = 0; play_idx < move_list_get_count(plays); play_idx++) {
    const Move *play = move_list_get_move(plays, play_idx);
    const uint64_t changed = bingo_odds_changed_lanes(board, play);
    const double probability = bingo_odds_test_after(odds, game, play, changed);
    assert(within_epsilon(probability,
                          bingo_odds_test_after(odds, game, play, every_lane)));
    assert(bingo_odds_lower_bound(odds, changed) <= probability + 1e-12);
    if (move_get_type(play) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
      assert(changed == 0);
      assert(within_epsilon(probability, 0.75));
    }
    string_builder_clear(sb);
    string_builder_add_move(sb, board, play, ld, false);
    const char *name = string_builder_peek(sb);
    const bool hedge = strcmp(name, "14J HE(D)GE") == 0;
    if (hedge) {
      assert(within_epsilon(probability, 0.875));
    }
    // Generating every rack's plays is slow, so it checks a sample.
    if (hedge || probability == 0.0 ||
        play_idx % BINGO_ODDS_TEST_MOVEGEN_STRIDE == 0) {
      assert(within_epsilon(probability,
                            bingo_odds_test_by_movegen(game, play, replies)));
    }
    if (probability == 0.0) {
      // Only the plays at M14 stop every bingo.
      assert(strncmp(name, "M14 ", 4) == 0);
      num_blocks++;
    }
  }
  assert(num_blocks == 4);
  string_builder_destroy(sb);
  move_list_destroy(replies);
  move_list_destroy(plays);
  bingo_odds_destroy(odds);
  game_destroy(game);
  config_destroy(config);
}

// The opponent's bingo probability after the play named play_name in game,
// by odds prepared for game, searching the lanes the play changes.
static double bingo_odds_test_named(const BingoOdds *odds, const Game *game,
                                    const char *play_name) {
  MoveList *plays = move_list_create(BINGO_ODDS_TEST_MOVE_CAPACITY);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = plays,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  const Board *board = game_get_board(game);
  StringBuilder *sb = string_builder_create();
  double probability = -1.0;
  for (int play_idx = 0; play_idx < move_list_get_count(plays); play_idx++) {
    const Move *play = move_list_get_move(plays, play_idx);
    string_builder_clear(sb);
    string_builder_add_move(sb, board, play, game_get_ld(game), false);
    if (strcmp(string_builder_peek(sb), play_name) == 0) {
      probability = bingo_odds_test_after(
          odds, game, play, bingo_odds_changed_lanes(board, play));
    }
  }
  string_builder_destroy(sb);
  move_list_destroy(plays);
  assert(probability >= 0.0);
  return probability;
}

// With two tiles in the bag the opponent's 36 racks are all counted:
// at ANNO51701_AFTER_AND_BAG2_CGP 20 of them bingo, and 4 after M14 EA.
static void test_bingo_odds_two_in_bag(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = config_create_or_die(
      "set -lex CSW24 -s1 equity -s2 equity -r1 all -r2 all -threads 1 "
      "-savesettings false -hr false");
  Game *game = config_game_create(config);
  load_cgp_or_die(game, ANNO51701_AFTER_AND_BAG2_CGP);
  BingoOdds *odds = bingo_odds_create();
  assert(bingo_odds_prepare(odds, game));
  assert(within_epsilon(bingo_odds_base(odds), 20.0 / 36.0));
  assert(
      within_epsilon(bingo_odds_test_named(odds, game, "M14 EA"), 4.0 / 36.0));
  bingo_odds_destroy(odds);
  game_destroy(game);
  config_destroy(config);
}

// With a full bag the racks are too many to list, and a fixed sample of
// them stands in: the odds are ready, the same each time they are prepared,
// and searching only the lanes a play changes still finds what searching
// every lane finds.
static void test_bingo_odds_sampled(void) {
  if (BOARD_DIM != 15) {
    return;
  }
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 all -r2 all -threads 1 "
      "-savesettings false -hr false");
  Game *game = config_game_create(config);
  load_cgp_or_die(game, DOUG_V_EMELY_CGP);
  BingoOdds *odds = bingo_odds_create();
  assert(bingo_odds_prepare(odds, game));
  const double base = bingo_odds_base(odds);
  assert(base >= 0.0 && base <= 1.0);
  BingoOdds *again = bingo_odds_create();
  assert(bingo_odds_prepare(again, game));
  assert(bingo_odds_base(again) == base);
  bingo_odds_destroy(again);

  MoveList *plays = move_list_create(BINGO_ODDS_TEST_MOVE_CAPACITY);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = plays,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  const Board *board = game_get_board(game);
  const uint64_t every_lane = ((uint64_t)1 << (BOARD_DIM * 2)) - 1;
  for (int play_idx = 0; play_idx < move_list_get_count(plays);
       play_idx += BINGO_ODDS_TEST_SAMPLED_STRIDE) {
    const Move *play = move_list_get_move(plays, play_idx);
    const uint64_t changed = bingo_odds_changed_lanes(board, play);
    const double probability = bingo_odds_test_after(odds, game, play, changed);
    assert(within_epsilon(probability,
                          bingo_odds_test_after(odds, game, play, every_lane)));
    assert(bingo_odds_lower_bound(odds, changed) <= probability + 1e-12);
  }
  move_list_destroy(plays);
  bingo_odds_destroy(odds);
  game_destroy(game);
  config_destroy(config);
}

void test_bingo_odds(void) {
  test_bingo_odds_every_play();
  test_bingo_odds_two_in_bag();
  test_bingo_odds_sampled();
}
