// Compares PlayChooser sim settings on the same positions (on demand,
// pcoracle). At each position a chooser of every arm picks a play within the
// same time on one thread, in an order shuffled by position. Where the arms
// disagree, one large simulation values every play chosen: the same number of
// rollouts for each, on shared draws, played to the end of the game, so that
// no arm's own horizon is the measure. Positions are the independent units.
//
// Settings come from the environment:
//   PCO_LEX        lexicon (default NWL23)
//   PCO_ARMS       plays:plies for each arm (default "15:2,15:4"), or
//                  plays:plies:rollouts to set the fewest rollouts a play gets
//                  as well; 0 is the chooser's own choice
//   PCO_BUDGET     seconds a play (default 1)
//   PCO_POSITIONS  positions (default 120)
//   PCO_FIRST      positions of the set to skip (default 0)
//   PCO_MIN_BAG    fewest tiles in the bag (default 5)
//   PCO_MAX_BAG    most tiles in the bag (default 86)
//   PCO_JUDGE      the judge's rollouts of each play (default 4000)
//   PCO_PRIORS     also judge what each arm's sim would choose if a play's
//                  static equity counted as this many rollouts (default none)
//   PCO_SECONDS    start no position after this long (default: no limit)
//   PCO_THREADS    positions at once, one thread each (default: every core)
//
// Each position prints a line, PCO <index> <bag> <spread>, then for each arm
// and each of its priors: arm, prior, rollouts, chosen play's index among the
// plays judged, its win percentage and its utility.
#include "play_chooser_oracle_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/compat/memory_info.h"
#include "../src/def/bai_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/sim_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/kwg.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/win_pct.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/play_chooser.h"
#include "../src/impl/simmer.h"
#include "../src/util/io_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum {
  PCO_MAX_ARMS = 16,
  PCO_MAX_PRIORS = 8,
  PCO_MAX_CHOICES = PCO_MAX_ARMS * (PCO_MAX_PRIORS + 1),
  PCO_MAX_THREADS = 64,
  PCO_LINE_SIZE = 16384,
};

typedef struct PcoArm {
  int plays;
  int plies;
  int min_rollouts;
} PcoArm;

typedef struct PcoShared {
  const Config *config;
  const Game *base;
  PcoArm arms[PCO_MAX_ARMS];
  int num_arms;
  double priors[PCO_MAX_PRIORS];
  int num_priors;
  double budget;
  int num_positions;
  int first;
  int min_bag;
  int max_bag;
  int judge_rollouts;
  int64_t deadline_ns;
  atomic_int next_position;
  cpthread_mutex_t print_mutex;
} PcoShared;

typedef struct PcoChoice {
  double prior;
  uint64_t rollouts;
  int arm;
  int play_index;
} PcoChoice;

static int pco_env_int(const char *name, int fallback) {
  const char *value = getenv(name);
  return value ? (int)strtol(value, NULL, 10) : fallback;
}

static uint64_t pco_mix(uint64_t value) {
  value += 0x9E3779B97F4A7C15ULL;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
  return value ^ (value >> 31);
}

// Position position_index of the set: a game of top static plays, stopped once
// the bag holds at most a target drawn evenly from the range asked for.
static void pco_load_position(const PcoShared *shared, int position_index,
                              Game *game) {
  MoveList *move_list = move_list_create(1);
  const uint64_t span =
      (uint64_t)shared->max_bag - (uint64_t)shared->min_bag + 1;
  bool found = false;
  for (uint64_t attempt = 0; !found; attempt++) {
    const uint64_t seed =
        pco_mix(((uint64_t)position_index << 16) + attempt + 1);
    game_reset(game);
    game_seed(game, seed);
    draw_starting_racks(game);
    const int target = shared->min_bag + (int)(pco_mix(seed) % span);
    while (!game_over(game) && bag_get_letters(game_get_bag(game)) > target) {
      play_move(get_top_equity_move(game, move_list), game, NULL);
    }
    found = !game_over(game) &&
            bag_get_letters(game_get_bag(game)) >= shared->min_bag;
  }
  move_list_destroy(move_list);
}

// The utility static equity alone gives a play: the win percentage table read
// for the opponent on turn, with the play's score and leave already counted.
static double pco_static_utility(const PcoShared *shared, const Game *game,
                                 const Move *move) {
  const int player_index = game_get_player_on_turn_index(game);
  const Equity spread =
      player_get_score(game_get_player(game, player_index)) -
      player_get_score(game_get_player(game, 1 - player_index)) +
      move_get_equity(move);
  int bag_after =
      bag_get_letters(game_get_bag(game)) - move_get_tiles_played(move);
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE || bag_after < 0) {
    bag_after = move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE
                    ? bag_get_letters(game_get_bag(game))
                    : 0;
  }
  const double win =
      1.0 - (double)win_pct_get(config_get_win_pcts(shared->config),
                                -(int)lround(equity_to_double(spread)),
                                (unsigned int)bag_after, RACK_SIZE, RACK_SIZE);
  return sim_utility_blend(win, spread,
                           config_get_utility_w_winpct(shared->config),
                           config_get_utility_w_spread(shared->config),
                           config_get_utility_spread_scale(shared->config));
}

// The play the sim would choose if each play's static utility counted as prior
// rollouts. The static utilities are shifted so that they agree with the sim on
// average: only how they rank and space the plays counts.
static const Move *pco_choose_with_prior(const PcoShared *shared,
                                         const Game *game,
                                         const SimResults *sim_results,
                                         double prior) {
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  double shift = 0.0;
  double total = 0.0;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *play = sim_results_get_simmed_play(sim_results, play_idx);
    const double rollouts = (double)simmed_play_get_num_rollouts(play);
    if (rollouts > 0) {
      shift += rollouts *
               (stat_get_mean(simmed_play_get_utility_stat(play)) -
                pco_static_utility(shared, game, simmed_play_get_move(play)));
      total += rollouts;
    }
  }
  if (total > 0) {
    shift /= total;
  }
  const Move *best = NULL;
  double best_value = 0.0;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *play = sim_results_get_simmed_play(sim_results, play_idx);
    const double rollouts = (double)simmed_play_get_num_rollouts(play);
    const double mean =
        rollouts > 0 ? stat_get_mean(simmed_play_get_utility_stat(play)) : 0.0;
    const double estimate =
        pco_static_utility(shared, game, simmed_play_get_move(play)) + shift;
    const double value =
        (rollouts * mean + prior * estimate) / (rollouts + prior);
    if (best == NULL || value > best_value) {
      best = simmed_play_get_move(play);
      best_value = value;
    }
  }
  return best;
}

static int pco_add_play(MoveList *plays, const Move *move) {
  const int count = move_list_get_count(plays);
  for (int play_idx = 0; play_idx < count; play_idx++) {
    if (compare_moves_without_equity(move_list_get_move(plays, play_idx), move,
                                     true) == -1) {
      return play_idx;
    }
  }
  move_copy(plays->moves[count], move);
  plays->count = count + 1;
  return count;
}

static void pco_judge(const PcoShared *shared, const Game *game,
                      const MoveList *plays, uint64_t seed, SimResults *results,
                      SimCtx **sim_ctx) {
  const int num_plays = move_list_get_count(plays);
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  SimArgs sim_args = {0};
  const uint64_t rollouts = (uint64_t)shared->judge_rollouts;
  sim_args_fill(MAX_PLIES, plays, num_plays, NULL,
                config_get_win_pcts(shared->config), NULL, thread_control, game,
                /*sim_with_inference=*/false,
                /*use_heat_map=*/false, /*num_threads=*/1, /*print_interval=*/0,
                num_plays, 1, seed, rollouts * (uint64_t)num_plays, rollouts,
                0.0, BAI_THRESHOLD_NONE, /*time_limit_seconds=*/0.0,
                BAI_SAMPLING_RULE_ROUND_ROBIN, /*cutoff=*/0.0,
                config_get_utility_w_winpct(shared->config),
                config_get_utility_w_spread(shared->config),
                config_get_utility_spread_scale(shared->config),
                /*use_margin_forecast=*/false, NULL, &sim_args);
  sim_args.finish_endgame = true;
  ErrorStack *error_stack = error_stack_create();
  simulate(&sim_args, sim_ctx, results, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  thread_control_destroy(thread_control);
}

static void *pco_worker(void *arg) {
  PcoShared *shared = arg;
  const Config *config = shared->config;
  ErrorStack *error_stack = error_stack_create();
  Game *game = game_duplicate(shared->base);
  MoveList *plays = move_list_create(PCO_MAX_CHOICES);
  SimResults *judge_results = sim_results_create(0.0);
  SimCtx *judge_ctx = NULL;
  PlayChooser *choosers[PCO_MAX_ARMS] = {NULL};
  for (int arm_idx = 0; arm_idx < shared->num_arms; arm_idx++) {
    const PlayChooserStrategy strategy = {
        .pre_endgame_eval = PLAY_CHOOSER_EVAL_SIM,
        .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
        .sim_plies = shared->arms[arm_idx].plies,
        .sim_max_candidates = shared->arms[arm_idx].plays,
        .sim_min_play_iterations = shared->arms[arm_idx].min_rollouts,
        .fixed_seconds_per_move = shared->budget,
        .win_pcts = config_get_win_pcts(config),
        .num_threads = 1,
        .utility_w_winpct = config_get_utility_w_winpct(config),
        .utility_w_spread = config_get_utility_w_spread(config),
        .utility_spread_scale = config_get_utility_spread_scale(config),
        .sim_bag_cycle = config_get_sim_bag_cycle(config),
        .sim_finish_endgame = config_get_sim_finish(config),
        .seed = 1 + (uint64_t)arm_idx,
    };
    choosers[arm_idx] = play_chooser_create(&strategy);
  }
  char *line = malloc_or_die(PCO_LINE_SIZE);
  while (shared->deadline_ns == 0 ||
         ctimer_monotonic_ns() < shared->deadline_ns) {
    const int position_index =
        shared->first + atomic_fetch_add(&shared->next_position, 1);
    if (position_index >= shared->first + shared->num_positions) {
      break;
    }
    pco_load_position(shared, position_index, game);
    PcoChoice choices[PCO_MAX_CHOICES];
    int num_choices = 0;
    plays->count = 0;
    int order[PCO_MAX_ARMS];
    for (int arm_idx = 0; arm_idx < shared->num_arms; arm_idx++) {
      order[arm_idx] = arm_idx;
    }
    for (int arm_idx = shared->num_arms - 1; arm_idx > 0; arm_idx--) {
      const int other =
          (int)(pco_mix((uint64_t)position_index * 64 + (uint64_t)arm_idx) %
                (uint64_t)(arm_idx + 1));
      const int swap = order[arm_idx];
      order[arm_idx] = order[other];
      order[other] = swap;
    }
    for (int order_idx = 0; order_idx < shared->num_arms; order_idx++) {
      const int arm_idx = order[order_idx];
      Move chosen;
      play_chooser_choose_move(choosers[arm_idx], game, &chosen, error_stack);
      assert(error_stack_is_empty(error_stack));
      const SimResults *sim_results =
          play_chooser_get_sim_results(choosers[arm_idx]);
      const uint64_t rollouts = sim_results_get_iteration_count(sim_results);
      choices[num_choices++] =
          (PcoChoice){0.0, rollouts, arm_idx, pco_add_play(plays, &chosen)};
      for (int prior_idx = 0; prior_idx < shared->num_priors; prior_idx++) {
        const Move *move = pco_choose_with_prior(shared, game, sim_results,
                                                 shared->priors[prior_idx]);
        choices[num_choices++] =
            (PcoChoice){shared->priors[prior_idx], rollouts, arm_idx,
                        pco_add_play(plays, move)};
      }
    }
    const int num_plays = move_list_get_count(plays);
    double wins[PCO_MAX_CHOICES] = {0};
    double utilities[PCO_MAX_CHOICES] = {0};
    if (num_plays > 1) {
      pco_judge(shared, game, plays, pco_mix(~(uint64_t)position_index),
                judge_results, &judge_ctx);
      for (int play_idx = 0; play_idx < num_plays; play_idx++) {
        const SimmedPlay *play =
            sim_results_get_simmed_play(judge_results, play_idx);
        const int plays_idx = pco_add_play(plays, simmed_play_get_move(play));
        assert(move_list_get_count(plays) == num_plays);
        wins[plays_idx] = stat_get_mean(simmed_play_get_win_pct_stat(play));
        utilities[plays_idx] =
            stat_get_mean(simmed_play_get_utility_stat(play));
      }
    }
    const int player_index = game_get_player_on_turn_index(game);
    int length = snprintf(
        line, PCO_LINE_SIZE, "PCO %d %d %d", position_index,
        bag_get_letters(game_get_bag(game)),
        equity_to_int(
            player_get_score(game_get_player(game, player_index)) -
            player_get_score(game_get_player(game, 1 - player_index))));
    for (int choice_idx = 0; choice_idx < num_choices; choice_idx++) {
      const PcoChoice *choice = &choices[choice_idx];
      length += snprintf(
          line + length, PCO_LINE_SIZE - (size_t)length,
          " | %d:%d:%d %g %llu %d %.6f %.6f", shared->arms[choice->arm].plays,
          shared->arms[choice->arm].plies,
          shared->arms[choice->arm].min_rollouts, choice->prior,
          (unsigned long long)choice->rollouts, choice->play_index,
          wins[choice->play_index], utilities[choice->play_index]);
      assert(length < PCO_LINE_SIZE);
    }
    cpthread_mutex_lock(&shared->print_mutex);
    printf("%s\n", line);
    (void)fflush(stdout);
    cpthread_mutex_unlock(&shared->print_mutex);
  }
  free(line);
  for (int arm_idx = 0; arm_idx < shared->num_arms; arm_idx++) {
    play_chooser_destroy(choosers[arm_idx]);
  }
  sim_ctx_destroy(judge_ctx);
  sim_results_destroy(judge_results);
  move_list_destroy(plays);
  game_destroy(game);
  error_stack_destroy(error_stack);
  return NULL;
}

void test_play_chooser_oracle(void) {
  const char *lexicon = getenv("PCO_LEX");
  char *settings = get_formatted_string(
      "set -lex %s -wmp true -s1 equity -s2 equity -r1 all -r2 all -threads 1 "
      "-savesettings false -autosave false -hr false",
      lexicon ? lexicon : "NWL23");
  ErrorStack *error_stack = error_stack_create();
  // The command line's defaults (its PAT weights among them), not the tests'.
  const ConfigArgs config_args = {.data_paths = DEFAULT_TEST_DATA_PATH,
                                  .use_wmp = true,
                                  .auto_tables = true};
  Config *config = config_create(&config_args, error_stack);
  assert(error_stack_is_empty(error_stack));
  load_and_exec_config_or_die(config, settings);
  free(settings);
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP_WITHOUT_OPTIONS);
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  const char *budget = getenv("PCO_BUDGET");
  PcoShared shared = {
      .config = config,
      .base = config_get_game(config),
      .budget = budget ? strtod(budget, NULL) : 1.0,
      .num_positions = pco_env_int("PCO_POSITIONS", 120),
      .first = pco_env_int("PCO_FIRST", 0),
      .min_bag = pco_env_int("PCO_MIN_BAG", 5),
      .max_bag = pco_env_int("PCO_MAX_BAG", 86),
      .judge_rollouts = pco_env_int("PCO_JUDGE", 4000),
  };
  const char *arms = getenv("PCO_ARMS");
  const char *cursor = arms ? arms : "15:2,15:4";
  while (*cursor != '\0') {
    char *end = NULL;
    assert(shared.num_arms < PCO_MAX_ARMS);
    PcoArm *arm = &shared.arms[shared.num_arms++];
    arm->plays = (int)strtol(cursor, &end, 10);
    assert(*end == ':');
    arm->plies = (int)strtol(end + 1, &end, 10);
    if (*end == ':') {
      arm->min_rollouts = (int)strtol(end + 1, &end, 10);
    }
    cursor = *end == ',' ? end + 1 : end;
  }
  const char *priors = getenv("PCO_PRIORS");
  cursor = priors ? priors : "";
  while (*cursor != '\0') {
    char *end = NULL;
    assert(shared.num_priors < PCO_MAX_PRIORS);
    shared.priors[shared.num_priors++] = strtod(cursor, &end);
    cursor = *end == ',' ? end + 1 : end;
  }
  const int seconds = pco_env_int("PCO_SECONDS", 0);
  if (seconds > 0) {
    shared.deadline_ns = ctimer_monotonic_ns() + (int64_t)seconds * 1000000000;
  }
  atomic_init(&shared.next_position, 0);
  cpthread_mutex_init(&shared.print_mutex);
  const int num_threads = pco_env_int("PCO_THREADS", get_num_cores());
  assert(num_threads <= PCO_MAX_THREADS);
  printf("PCO lexicon %s\n",
         kwg_get_name(player_get_kwg(game_get_player(shared.base, 0))));
  cpthread_t threads[PCO_MAX_THREADS];
  for (int thread_idx = 0; thread_idx < num_threads; thread_idx++) {
    cpthread_create(&threads[thread_idx], pco_worker, &shared);
  }
  for (int thread_idx = 0; thread_idx < num_threads; thread_idx++) {
    cpthread_join(threads[thread_idx]);
  }
  config_destroy(config);
}
