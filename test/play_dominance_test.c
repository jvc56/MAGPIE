#include "play_dominance_test.h"

#include "../src/def/bai_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/move_defs.h"
#include "../src/ent/bai_result.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/play_dominance.h"
#include "../src/util/io_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

enum {
  DOMINANCE_MOVE_CAPACITY = 100000,
  // The plays of a position searched for pairs, and the pairs played on from.
  DOMINANCE_NUM_PLAYS = 300,
  DOMINANCE_MAX_PAIRS = 3,
  DOMINANCE_PLAYOUTS_PER_PAIR = 8,
};

// The position of the user report: 1O WeEP and 1O WEeP differ by a point.
#define REPORTED_CGP                                                           \
  "3M3URIC4/VElARIUM1Z2L2/1N1R4JA2OY1/1D1K4OR2OO1/TUQUE3B1O1NO1/"              \
  "1R1P6V1IFF/1E4WHOLE1E1A/AS5EXINES1D/B9I4/E9N4/I2SELADANG4/GAITT10/H14/"     \
  "15/15 EIPRTW?/ 0/0 0 -lex CSW21;"

static bool dominance_same_future(const Config *config, const char *play_1,
                                  const char *play_2) {
  const Game *game = config_get_game(config);
  const char *play_strings[] = {play_1, play_2};
  ValidatedMoves *validated_moves[2];
  for (int play_idx = 0; play_idx < 2; play_idx++) {
    validated_moves[play_idx] = validated_moves_create_and_assert_status(
        game, 0, play_strings[play_idx], false, true, ERROR_STATUS_SUCCESS);
  }
  const Move *move_1 = validated_moves_get_move(validated_moves[0], 0);
  const Move *move_2 = validated_moves_get_move(validated_moves[1], 0);
  const bool same_future = play_dominance_same_future(game, move_1, move_2);
  // It does not depend on the order of the plays.
  assert(play_dominance_same_future(game, move_2, move_1) == same_future);
  for (int play_idx = 0; play_idx < 2; play_idx++) {
    validated_moves_destroy(validated_moves[play_idx]);
  }
  return same_future;
}

static void dominance_generate(Game *game, MoveList *move_list) {
  const MoveGenArgs args = {
      .game = game,
      .move_list = move_list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_SCORE,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves_for_game(&args);
}

// Plays the game on from after each of two plays with the same tiles drawn,
// one random play a turn, and requires every turn to have the same plays, for
// the same scores.
static void assert_futures_are_the_same(const Game *game, const Move *play_1,
                                        const Move *play_2,
                                        MoveList *const *move_lists,
                                        XoshiroPRNG *prng) {
  Game *games[2] = {game_duplicate(game), game_duplicate(game)};
  const Move *plays[2] = {play_1, play_2};
  const int opp_index = 1 - game_get_player_on_turn_index(game);
  const uint64_t seed = prng_next(prng);
  for (int game_idx = 0; game_idx < 2; game_idx++) {
    game_seed(games[game_idx], seed);
    return_rack_to_bag(games[game_idx], opp_index);
    draw_to_full_rack(games[game_idx], opp_index);
    play_move(plays[game_idx], games[game_idx], NULL);
  }
  while (game_get_game_end_reason(games[0]) == GAME_END_REASON_NONE) {
    SortedMoveList *sorted_moves[2];
    for (int game_idx = 0; game_idx < 2; game_idx++) {
      dominance_generate(games[game_idx], move_lists[game_idx]);
      sorted_moves[game_idx] = sorted_move_list_create(move_lists[game_idx]);
    }
    assert(sorted_moves[0]->count == sorted_moves[1]->count);
    for (int move_idx = 0; move_idx < sorted_moves[0]->count; move_idx++) {
      assert(move_get_score(sorted_moves[0]->moves[move_idx]) ==
             move_get_score(sorted_moves[1]->moves[move_idx]));
      assert_moves_are_equal(sorted_moves[0]->moves[move_idx],
                             sorted_moves[1]->moves[move_idx]);
    }
    const int next_idx =
        (int)prng_get_random_number(prng, (uint64_t)sorted_moves[0]->count);
    for (int game_idx = 0; game_idx < 2; game_idx++) {
      play_move(sorted_moves[game_idx]->moves[next_idx], games[game_idx], NULL);
      sorted_move_list_destroy(sorted_moves[game_idx]);
    }
  }
  // The games end apart by what the plays did.
  int spreads[2];
  for (int game_idx = 0; game_idx < 2; game_idx++) {
    spreads[game_idx] = equity_to_int(
        player_get_score(game_get_player(games[game_idx], 1 - opp_index)) -
        player_get_score(game_get_player(games[game_idx], opp_index)));
    game_destroy(games[game_idx]);
  }
  assert(spreads[0] - spreads[1] ==
         equity_to_int(move_get_score(play_1) - move_get_score(play_2)));
}

// Positions with plays that differ only in dead blanks, found by searching 200
// games of random strong plays, and those of the tests below.
static const char *const dominance_cgps[] = {
    REPORTED_CGP,
    CACHEXIC_CGP,
    "15/15/15/15/15/5CAW7/6DORK5/7FEY1OON1/9EUOI2/15/15/15/15/15/15 "
    "AEJOST?/ACEOTV? 55/42 0 -lex CSW21;",
    "1J13/1AT12/2R1W10/2OBE10/2GUM10/3L11/3G11/2EYEbARS6/5O9/4AW9/4LI9/"
    "4AE1FAVOR3/2DOY4A5/1CAKED1QIN5/4DIXI1T5 EHLRSU?/EINNNSV 146/245 0 "
    "-lex CSW21;",
    "15/15/15/15/15/15/5VOL7/6OILCUPs2/5EFT7/2BROW9/3EX10/3PORTA7/2JO3N7/"
    "1KATI2T7/7I7 BIORRZ?/EGGINSU 94/199 0 -lex CSW21;",
    "15/15/15/15/4P10/4U10/4J10/4A1QI7/4HOI8/15/15/15/15/15/15 "
    "EEHSUX?/ORTYYZ? 19/56 0 -lex CSW21;",
    "15/15/15/3X11/3UP10/4U10/4J10/mOTZA1QI7/4HOI8/15/15/15/15/15/15 "
    "EEHNPS?/CEEGRYY 41/125 0 -lex CSW21;",
    "15/11B3/7TRICING1/11P3/10ZETA1/8TYED3/7FEOD4/FOID2YUM6/3EIKOnES5/"
    "1MEW5HINT2/15/15/15/15/15 ACNNRS?/AAILNRR 127/205 0 -lex CSW21;",
};

static void test_play_dominance_playouts(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all");
  MoveList *move_list = move_list_create(DOMINANCE_MOVE_CAPACITY);
  MoveList *playout_move_lists[2] = {move_list_create(DOMINANCE_MOVE_CAPACITY),
                                     move_list_create(DOMINANCE_MOVE_CAPACITY)};
  XoshiroPRNG *prng = prng_create(31);
  const int num_cgps = sizeof(dominance_cgps) / sizeof(dominance_cgps[0]);
  for (int cgp_idx = 0; cgp_idx < num_cgps; cgp_idx++) {
    char *cgp_command = get_formatted_string("cgp %s", dominance_cgps[cgp_idx]);
    load_and_exec_config_or_die(config, cgp_command);
    free(cgp_command);
    Game *game = config_get_game(config);
    dominance_generate(game, move_list);
    SortedMoveList *plays = sorted_move_list_create(move_list);
    const int num_plays =
        plays->count < DOMINANCE_NUM_PLAYS ? plays->count : DOMINANCE_NUM_PLAYS;
    int num_pairs = 0;
    for (int play_idx = 1; play_idx < num_plays; play_idx++) {
      for (int other_idx = 0; other_idx < play_idx; other_idx++) {
        if (num_pairs >= DOMINANCE_MAX_PAIRS ||
            !play_dominance_same_future(game, plays->moves[other_idx],
                                        plays->moves[play_idx])) {
          continue;
        }
        for (int playout_idx = 0; playout_idx < DOMINANCE_PLAYOUTS_PER_PAIR;
             playout_idx++) {
          assert_futures_are_the_same(game, plays->moves[other_idx],
                                      plays->moves[play_idx],
                                      playout_move_lists, prng);
        }
        num_pairs++;
      }
    }
    assert(num_pairs > 0);
    sorted_move_list_destroy(plays);
  }
  prng_destroy(prng);
  move_list_destroy(playout_move_lists[0]);
  move_list_destroy(playout_move_lists[1]);
  move_list_destroy(move_list);
  config_destroy(config);
}

static void test_play_dominance_positions(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all");
  load_and_exec_config_or_die(config, "cgp " REPORTED_CGP);
  assert(dominance_same_future(config, "O1 WeEP", "O1 WEeP"));
  // Other letters, other squares, and a different tile kept.
  assert(!dominance_same_future(config, "O1 WeEP", "O1 WEeR"));

  load_and_exec_config_or_die(config, "cgp " CACHEXIC_CGP);
  assert(dominance_same_future(config, "A1 cACHEXIC", "A1 CAcHEXIC"));

  // An opening play can be crossed anywhere.
  load_and_exec_config_or_die(config,
                              "cgp " EMPTY_CGP_WITHOUT_OPTIONS " -lex CSW21;");
  load_and_exec_config_or_die(config, "rack EEPRTW?");
  assert(!dominance_same_future(config, "8H WeEP", "8H WEeP"));
  config_destroy(config);
}

// The same rule, as a sim uses it: the lower-scoring play is never the best,
// ranks last and is hardly sampled, whichever index it has.
static void test_play_dominance_sim(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-plies 2 -threads 2 -numplays 15 -it 2000 -minplayiterations 10 "
      "-scond none -sr tt -seed 3");
  load_and_exec_config_or_die(config, "cgp " REPORTED_CGP);
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "sim");
  SimResults *sim_results = config_get_sim_results(config);
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  int num_dominated = 0;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *play = sim_results_get_simmed_play(sim_results, play_idx);
    if (!simmed_play_get_is_dominated(play)) {
      continue;
    }
    num_dominated++;
    assert(play_idx != sim_results_get_best_move_index(sim_results));
    assert(play_idx !=
           bai_result_get_best_arm(sim_results_get_bai_result(sim_results)));
  }
  assert(num_dominated > 0);
  assert(sim_results_lock_and_sort_display_simmed_plays(sim_results));
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    assert(simmed_play_get_is_dominated(
               sim_results_get_display_simmed_play(sim_results, play_idx)) ==
           (play_idx >= num_plays - num_dominated));
  }
  sim_results_unlock_display_infos(sim_results);

  // With no other plays, the sim is over once the better one has enough samples
  // to report. Nothing is spent on telling them apart, beyond the two rounds of
  // 32 that are laid out before there are results to go by.
  load_and_exec_config_or_die(config, "set -scond 99 -sbagcycle false");
  load_and_exec_config_or_die(config, "cgp " REPORTED_CGP);
  load_and_exec_config_or_die(config, "addmoves O1 WEeP,O1 WeEP");
  load_and_exec_config_or_die(config, "sim");
  sim_results = config_get_sim_results(config);
  assert(sim_results_get_number_of_plays(sim_results) == 2);
  BAIResult *bai_result = sim_results_get_bai_result(sim_results);
  assert(bai_result_get_status(bai_result) == BAI_RESULT_STATUS_THRESHOLD);
  const int best_idx = sim_results_get_best_move_index(sim_results);
  assert(simmed_play_get_num_rollouts(sim_results_get_simmed_play(
             sim_results, best_idx)) >= BAI_MIN_PROVEN_SAMPLES);
  assert(bai_result_get_num_samples(bai_result) <= 20 + 2 * 32);
  assert(best_idx == bai_result_get_best_arm(bai_result));
  assert(move_get_score(simmed_play_get_move(sim_results_get_simmed_play(
             sim_results, best_idx))) == int_to_equity(47));
  config_destroy(config);
}

void test_play_dominance(void) {
  test_play_dominance_positions();
  test_play_dominance_sim();
  test_play_dominance_playouts();
}
