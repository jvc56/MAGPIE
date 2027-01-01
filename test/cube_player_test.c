#include "cube_player_test.h"

#include "../src/ent/autoplay_results.h"
#include "../src/ent/cube.h"
#include "../src/ent/cube_strategy.h"
#include "../src/ent/cube_style.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/impl/config.h"
#include "../src/impl/cube_player.h"
#include "../src/impl/play_chooser.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  FULL_BAG = 86,
  NUM_DRAWS = 4000,
};

// The bag is empty, and the player on turn wins by 80 with best play.
static const char *const WON_ENDGAME_CGP =
    "cgp GATELEGs1POGOED/R4MOOLI3X1/AA10U2/YU4BREDRIN2/1TITULE3E1IN1/"
    "1E4N3c1BOK/1C2O4CHARD1/QI1FLAWN2E1OE1/IS2E1HIN1A1W2/1MOTIVATE1T1S2/"
    "1S2N5S4/3PERJURY5/15/15/15 FV/AADIZ 542/388 0";

static const CubeStyle MIXED_STYLE = {.type = CUBE_STYLE_MIXED};
static const CubeStyle NEVER_STYLE = {.type = CUBE_STYLE_NEVER_DOUBLES};

static void assert_is_chance(const double chance) {
  assert(chance >= 0.0);
  assert(chance <= 1.0);
}

static void test_cube_strategy(void) {
  const CubeStrategyRack ordinary = {.score = 30.0, .leave_value = 2.0};
  const CubeStrategyRack bingo = {.score = 80.0, .is_bingo = true};
  const CubeStrategyRack blank = {
      .score = 30.0, .leave_value = 25.0, .num_blanks = 1};
  for (int bag_letters = 1; bag_letters <= FULL_BAG; bag_letters++) {
    double last_public_chance = 0.0;
    for (int lead = -300; lead <= 300; lead += 10) {
      // A bigger lead is a better chance, and so is a better rack.
      const double public_chance =
          cube_strategy_get_public_win_chance(lead, bag_letters);
      assert_is_chance(public_chance);
      assert(public_chance >= last_public_chance);
      last_public_chance = public_chance;
      const double chance =
          cube_strategy_get_doubler_win_chance(lead, bag_letters, &ordinary);
      const double chance_against =
          cube_strategy_get_win_chance_against(lead, bag_letters, &ordinary);
      assert_is_chance(chance);
      assert_is_chance(chance_against);
      if (abs(lead) <= 60 && bag_letters >= 14) {
        assert(cube_strategy_get_doubler_win_chance(lead, bag_letters, &bingo) >
               chance);
        assert(cube_strategy_get_doubler_win_chance(lead, bag_letters, &blank) >
               chance);
        assert(cube_strategy_get_win_chance_against(lead, bag_letters, &bingo) <
               chance_against);
        assert(cube_strategy_get_win_chance_against(lead, bag_letters, &blank) <
               chance_against);
      }
      for (int is_redouble = 0; is_redouble < 2; is_redouble++) {
        assert_is_chance(cube_strategy_get_double_probability(
            is_redouble, bag_letters, public_chance, chance));
        assert_is_chance(cube_strategy_get_accept_probability(
            is_redouble, bag_letters, public_chance, chance_against));
      }
    }
  }
  // Clear cases. A chance of 0 or 1 is no error, and neither is a bag that is
  // larger than any in training.
  for (int is_redouble = 0; is_redouble < 2; is_redouble++) {
    assert(cube_strategy_get_double_probability(is_redouble, 50, 0.4, 0.35) <
           0.05);
    assert(cube_strategy_get_double_probability(is_redouble, 50, 0.8, 0.9) >
           0.9);
    assert(cube_strategy_get_accept_probability(is_redouble, 50, 0.7, 0.4) >
           0.95);
    assert(cube_strategy_get_accept_probability(is_redouble, 50, 0.9, 0.97) <
           0.05);
    assert_is_chance(
        cube_strategy_get_double_probability(is_redouble, 50, 0.0, 1.0));
    assert_is_chance(
        cube_strategy_get_accept_probability(is_redouble, 50, 1.0, 0.0));
  }
  assert(within_epsilon(cube_strategy_get_public_win_chance(40, FULL_BAG),
                        cube_strategy_get_public_win_chance(40, 180)));
}

static Cube get_pending_cube(const int doubler_index) {
  Cube cube;
  cube_reset(&cube, 64);
  cube_double(&cube, doubler_index);
  return cube;
}

// Whether the two decisions saw the same position.
static bool have_same_chances(const CubeDecision *decision1,
                              const CubeDecision *decision2) {
  return within_epsilon(decision1->probability, decision2->probability) &&
         within_epsilon(decision1->public_win_chance,
                        decision2->public_win_chance) &&
         within_epsilon(decision1->win_chance, decision2->win_chance);
}

static void test_cube_player_with_bag(void) {
  Config *config = config_create_or_die("set -lex CSW21");
  // Player 1, on turn, is 45 ahead.
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/4RETINAS4/15/15/15/15/15/15/15 "
              "AEGILNT/BEEOTUV 145/100 0");
  Game *game = config_get_game(config);
  Cube cube;
  cube_reset(&cube, 64);
  const Cube pending_cube = get_pending_cube(0);

  // The player doubles, and accepts, as often as the decision says.
  CubePlayer *cube_player = cube_player_create(&MIXED_STYLE, NULL, 1);
  CubeDecision double_decision;
  CubeDecision accept_decision;
  int num_doubles = 0;
  int num_accepts = 0;
  for (int draw_idx = 0; draw_idx < NUM_DRAWS; draw_idx++) {
    cube_player_decide_double(cube_player, game, &cube, &double_decision);
    num_doubles += double_decision.is_yes ? 1 : 0;
    cube_player_decide_accept(cube_player, game, &pending_cube,
                              &accept_decision);
    num_accepts += accept_decision.is_yes ? 1 : 0;
  }
  assert(fabs((double)num_doubles / NUM_DRAWS - double_decision.probability) <
         0.04);
  assert(fabs((double)num_accepts / NUM_DRAWS - accept_decision.probability) <
         0.04);
  assert(double_decision.win_chance > double_decision.public_win_chance);
  assert(within_epsilon(double_decision.public_win_chance,
                        accept_decision.public_win_chance));
  // Deciding leaves the game alone.
  assert(game_get_player_on_turn_index(game) == 0);
  assert(!game_over(game));

  // The same seed decides alike.
  CubePlayer *players[2] = {cube_player_create(&MIXED_STYLE, NULL, 7),
                            cube_player_create(&MIXED_STYLE, NULL, 7)};
  for (int draw_idx = 0; draw_idx < 100; draw_idx++) {
    CubeDecision decisions[2];
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      cube_player_decide_double(players[player_idx], game, &cube,
                                &decisions[player_idx]);
    }
    assert(decisions[0].is_yes == decisions[1].is_yes);
  }
  cube_player_destroy(players[0]);
  cube_player_destroy(players[1]);

  // One that never doubles sees the same chances, and accepts as often.
  CubePlayer *never_player = cube_player_create(&NEVER_STYLE, NULL, 1);
  CubeDecision decision;
  cube_player_decide_double(never_player, game, &cube, &decision);
  assert(!decision.is_yes);
  assert(within_epsilon(decision.probability, 0.0));
  assert(within_epsilon(decision.win_chance, double_decision.win_chance));
  cube_player_decide_accept(never_player, game, &pending_cube, &decision);
  assert(have_same_chances(&decision, &accept_decision));
  cube_player_destroy(never_player);

  // The player who answers doesn't know the doubler's rack, nor the doubler
  // theirs.
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/4RETINAS4/15/15/15/15/15/15/15 "
              "IIUUVWW/BEEOTUV 145/100 0");
  game = config_get_game(config);
  cube_player_decide_accept(cube_player, game, &pending_cube, &decision);
  assert(have_same_chances(&decision, &accept_decision));
  load_and_exec_config_or_die(
      config, "cgp 15/15/15/15/15/15/15/4RETINAS4/15/15/15/15/15/15/15 "
              "AEGILNT/IIUUVWW 145/100 0");
  game = config_get_game(config);
  cube_player_decide_double(cube_player, game, &cube, &decision);
  assert(have_same_chances(&decision, &double_decision));

  // What a play opens or endangers is no part of what the strategy sees, so
  // other settings for it change nothing here.
  load_and_exec_config_or_die(config, "set -pat auto -pegadjust auto");
  game = config_get_game(config);
  cube_player_decide_double(cube_player, game, &cube, &decision);
  assert(within_epsilon(decision.public_win_chance,
                        double_decision.public_win_chance));
  assert(fabs(decision.win_chance - double_decision.win_chance) < 0.03);
  cube_player_destroy(cube_player);
  config_destroy(config);
}

// Checks the decisions of the cube player, or of play_chooser unless it is
// NULL, for the player on turn, who wins, ties or loses the game.
static void assert_known_result(PlayChooser *play_chooser, Game *game,
                                const double result) {
  ErrorStack *error_stack = error_stack_create();
  CubePlayer *cube_player = cube_player_create(&MIXED_STYLE, NULL, 1);
  const int doubler_index = game_get_player_on_turn_index(game);
  Cube cube;
  cube_reset(&cube, 64);
  const Cube pending_cube = get_pending_cube(doubler_index);
  CubeDecision double_decision;
  CubeDecision accept_decision;
  if (play_chooser == NULL) {
    cube_player_decide_double(cube_player, game, &cube, &double_decision);
    cube_player_decide_accept(cube_player, game, &pending_cube,
                              &accept_decision);
  } else {
    play_chooser_decide_double(play_chooser, game, &cube, &double_decision,
                               error_stack);
    play_chooser_decide_accept(play_chooser, game, &pending_cube,
                               &accept_decision, error_stack);
  }
  assert(error_stack_is_empty(error_stack));
  assert(within_epsilon(double_decision.win_chance, result));
  assert(within_epsilon(accept_decision.win_chance, result));
  assert(double_decision.is_yes == (result > 0.5));
  assert(accept_decision.is_yes == (result <= 0.5));
  assert(game_get_player_on_turn_index(game) == doubler_index);
  assert(!game_over(game));
  cube_player_destroy(cube_player);
  error_stack_destroy(error_stack);
}

static void test_cube_player_without_bag(void) {
  Config *config = config_create_or_die("set -lex CSW21");
  load_and_exec_config_or_die(config, WON_ENDGAME_CGP);
  Game *game = config_get_game(config);
  assert(cube_player_knows_racks(game));
  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .endgame_plies = 3,
      .num_threads = 1,
      .challenge_decision_seconds = 20.0,
      .endgame_tt_fraction = 0.01,
      .seed = 1};
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  // The player on turn wins, and then trails by enough to lose.
  assert_known_result(NULL, game, 1.0);
  assert_known_result(play_chooser, game, 1.0);
  Player *player = game_get_player(game, 0);
  player_set_score(player, player_get_score(player) - int_to_equity(300));
  assert_known_result(NULL, game, 0.0);
  assert_known_result(play_chooser, game, 0.0);
  play_chooser_destroy(play_chooser);

  // A tie is worth nothing, so nobody gains by doubling and nobody loses by
  // accepting. One that never doubles doesn't double a won game either.
  Cube cube;
  cube_reset(&cube, 64);
  CubeDecision decision;
  cube_player_decide_accept_from_spread(0.0, &decision);
  assert(decision.is_yes);
  assert(within_epsilon(decision.win_chance, 0.5));
  CubePlayer *cube_player = cube_player_create(&MIXED_STYLE, NULL, 1);
  cube_player_decide_double_from_spread(cube_player, &cube, 0, 0.0, &decision);
  assert(!decision.is_yes);
  cube_player_decide_double_from_spread(cube_player, &cube, 0, 1.0, &decision);
  assert(decision.is_yes);
  cube_player_destroy(cube_player);
  cube_player = cube_player_create(&NEVER_STYLE, NULL, 1);
  cube_player_decide_double_from_spread(cube_player, &cube, 0, 1.0, &decision);
  assert(!decision.is_yes);
  cube_player_destroy(cube_player);
  config_destroy(config);
}

// The figures of autoplay's results that follow "cube".
typedef struct CubeResults {
  int limit;
  double points_stdev;
  int num_doubles[2];
  int num_accepted[2];
  int num_declined;
} CubeResults;

static char *run_autoplay(Config *config, const char *cmd) {
  load_and_exec_config_or_die(config, cmd);
  return autoplay_results_to_string(config_get_autoplay_results(config),
                                    /*human_readable=*/false,
                                    /*show_divergent=*/false);
}

static CubeResults run_cube_autoplay(Config *config, const char *cmd) {
  char *results_str = run_autoplay(config, cmd);
  const char *cube_str = strstr(results_str, "cube ");
  assert(cube_str);
  // "cube", its limit, player one's points a game and their standard deviation,
  // and then counts.
  StringSplitter *fields = split_string_by_whitespace(cube_str, true);
  assert(string_splitter_get_number_of_items(fields) > 8);
  int counts[5];
  ErrorStack *error_stack = error_stack_create();
  for (int count_idx = 0; count_idx < 5; count_idx++) {
    counts[count_idx] = string_to_int(
        string_splitter_get_item(fields, 4 + count_idx), error_stack);
  }
  const CubeResults results = {
      .limit = string_to_int(string_splitter_get_item(fields, 1), error_stack),
      .points_stdev =
          string_to_double(string_splitter_get_item(fields, 3), error_stack),
      .num_doubles = {counts[0], counts[1]},
      .num_accepted = {counts[2], counts[3]},
      .num_declined = counts[4]};
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  string_splitter_destroy(fields);
  free(results_str);
  return results;
}

static void test_cube_autoplay(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -s1 equity -s2 equity -r1 best -r2 best -numplays 1 "
      "-threads 4 -cube 64");
  CubeResults results =
      run_cube_autoplay(config, "autoplay games 200 -gp true -seed 3");
  assert(results.limit == 64);
  // A double is accepted, or ends the game.
  assert(results.num_doubles[0] + results.num_doubles[1] ==
         results.num_accepted[0] + results.num_accepted[1] +
             results.num_declined);
  assert(results.num_accepted[0] > 0);
  assert(results.num_accepted[1] > 0);
  assert(results.num_declined > 0);
  assert(results.num_declined < 400);

  char *human_readable_str = autoplay_results_to_string(
      config_get_autoplay_results(config), /*human_readable=*/true,
      /*show_divergent=*/true);
  assert(strstr(human_readable_str, "Doubling cube"));
  assert(strstr(human_readable_str, "Final stakes:  1: "));
  assert(strstr(human_readable_str, "Game End Reason Declined:"));
  free(human_readable_str);

  // The number of threads makes no difference.
  char *results_str1 =
      run_autoplay(config, "autoplay games 40 -gp false -seed 5 -threads 1");
  char *results_str2 =
      run_autoplay(config, "autoplay games 40 -gp false -seed 5 -threads 3");
  assert_strings_equal(results_str1, results_str2);
  free(results_str1);
  free(results_str2);

  // A limit of 2 leaves room for one double a game.
  results = run_cube_autoplay(config, "autoplay games 100 -cube 2 -seed 3");
  assert(results.num_doubles[0] + results.num_doubles[1] <= 100);

  // One player that never doubles, and then two: then every game is worth a
  // point, and none ends early.
  results = run_cube_autoplay(
      config, "autoplay games 100 -cube 64 -cubeplayer2 never -seed 3");
  assert(results.num_doubles[0] > 0);
  assert(results.num_doubles[1] == 0);
  results =
      run_cube_autoplay(config, "autoplay games 100 -cubeplayer never -seed 3");
  assert(results.num_doubles[0] == 0);
  assert(results.num_declined == 0);
  assert(results.points_stdev < 1.01);

  // With the bag empty PlayChoosers solve the endgame to decide.
  results = run_cube_autoplay(
      config, "autoplay games 4 -cubeplayer mixed -pc1 1000 -pc2 1000 -seed 3");
  assert(results.num_doubles[0] + results.num_doubles[1] > 0);

  // Records that learn from the ends of games refuse a cube.
  assert_config_exec_status(config, "autoplay winpct 10 -pc1 -1 -pc2 -1",
                            ERROR_STATUS_AUTOPLAY_INVALID_OPTIONS);
  assert_config_exec_status(config, "set -cubeplayer sometimes",
                            ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_CUBE_PLAYER);
  // Without a cube the results don't mention one.
  char *results_str = run_autoplay(config, "autoplay games 10 -cube 0");
  assert(!strstr(results_str, "cube"));
  free(results_str);
  config_destroy(config);
}

// Checks that the command's answer begins with either verdict.
static void assert_choose_cube(Config *config, const char *cmd,
                               const char *verdict1, const char *verdict2) {
  ErrorStack *error_stack = error_stack_create();
  char *result = NULL;
  config_load_command(config, cmd, error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(config_run_str_api_command(config, error_stack, &result));
  assert(error_stack_is_empty(error_stack));
  assert(has_prefix(verdict1, result) || has_prefix(verdict2, result));
  free(result);
  error_stack_destroy(error_stack);
}

static void test_choose_cube(void) {
  Config *config = config_create_or_die("set -lex CSW21 -cube 4");
  // The player on turn needs a rack, which the command can give.
  assert_config_exec_status(config, "choosecube",
                            ERROR_STATUS_CUBE_PLAYER_NEEDS_RACK);
  assert_config_exec_status(config, "choosecube ZZZZZZZ",
                            ERROR_STATUS_CONFIG_LOAD_RACK_NOT_IN_BAG);
  assert_choose_cube(config, "choosecube RETINAS", "double ", "play ");
  assert_config_exec_status(config, "rack RETINAS", ERROR_STATUS_SUCCESS);
  assert_choose_cube(config, "choosecube", "double ", "play ");
  // It changes nothing.
  assert(game_history_get_last_offer(config_get_game_history(config)) ==
         CUBE_OFFER_NONE);
  assert(!rack_is_empty(
      player_get_rack(game_get_player(config_get_game(config), 0))));

  // Then the other player answers, who has no rack yet.
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "choosecube",
                            ERROR_STATUS_CUBE_PLAYER_NEEDS_RACK);
  assert_choose_cube(config, "choosecube BOBWEEZ", "accept ", "decline ");
  assert_config_exec_status(config, "accept", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "choosecube",
                            ERROR_STATUS_DOUBLE_NOT_ALLOWED);
  assert_config_exec_status(config, "commit 8D RETINAS", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "set -cube 0", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "newgame", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "choosecube RETINAS",
                            ERROR_STATUS_DOUBLE_NOT_ALLOWED);

  // The result is known: the player on turn doubles, and the other declines.
  load_and_exec_config_or_die(config, "set -cube 64 -threads 1");
  load_and_exec_config_or_die(config, WON_ENDGAME_CGP);
  assert_choose_cube(config, "choosecube", "double 1.000 1.000 1.000\n",
                     "double 1.000 1.000 1.000\n");
  assert_config_exec_status(config, "double", ERROR_STATUS_SUCCESS);
  assert_choose_cube(config, "choosecube", "decline 0.000 1.000 1.000\n",
                     "decline 0.000 1.000 1.000\n");
  config_destroy(config);
}

void test_cube_player(void) {
  test_cube_strategy();
  test_cube_player_with_bag();
  test_cube_player_without_bag();
  test_cube_autoplay();
  test_choose_cube();
}
