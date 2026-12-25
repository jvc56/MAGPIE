// Compares versions of PlayChooser on the same positions (on demand, pcoracle).
// At each position a chooser of every arm picks a play within the same time, in
// an order shuffled by position. Where the arms disagree, one large simulation
// values every play chosen: the same number of rollouts for each, on shared
// draws, played to the end of the game, so that no arm's own horizon is the
// measure. It draws the opponent's rack around the tiles they really kept, so
// that inferring them counts. Positions are the independent units.
//
// Settings come from the environment:
//   PCO_LEX        lexicon (default NWL23)
//   PCO_ARMS       the arms, separated by commas (default "15:2,15:4"). An arm
//                  is a list of these, separated by spaces:
//                    P:L or P:L:R   plays, plies and fewest rollouts a play
//                                   (0: the chooser's own choice)
//                    pcNAME=VALUE   one of PlayChooser's own settings
//                    KEY=NUMBER     a field with no setting (see PCO_FIELDS)
//                    today          PlayChooser as it was at 68652cbb9
//                    name=NAME      what to call the arm in the output
//   PCO_BUDGET     thread-seconds a play (default 1)
//   PCO_POSITIONS  positions (default 120)
//   PCO_FIRST      positions of the set to skip (default 0)
//   PCO_MIN_BAG    fewest tiles in the bag (default 5)
//   PCO_MAX_BAG    most tiles in the bag (default 86)
//   PCO_PAST       how many of the last turns before a position a short sim
//                  plays, and the arms are told of (default 4). The turns
//                  before them are top static plays
//   PCO_JUDGE      the judge's rollouts of each play (default 3000), 0 for none
//   PCO_PRIORS     also judge what each arm's sim would choose if a play's
//                  static equity counted as this many rollouts (default none)
//   PCO_SECONDS    start no position after this long (default: no limit)
//   PCO_THREADS    positions at once, one thread each (default: every core)
//
// Each position prints a line that starts with PCO and holds KEY=VALUE pairs:
// first the position's, then after each " | " one choice's.
#include "play_chooser_oracle_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/compat/memory_info.h"
#include "../src/def/bai_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/play_chooser_setting_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/sim_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/inference_temperatures.h"
#include "../src/ent/kwg.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/win_pct.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/move_gen_base.h"
#include "../src/impl/play_chooser.h"
#include "../src/impl/simmer.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  PCO_MAX_ARMS = 16,
  PCO_MAX_PRIORS = 8,
  PCO_MAX_CHOICES = PCO_MAX_ARMS * (PCO_MAX_PRIORS + 1),
  PCO_MAX_THREADS = 64,
  PCO_LINE_SIZE = 65536,
  PCO_NAME_SIZE = 128,
  PCO_MAX_PAST = 8,
  // The sims that play the turns before a position.
  PCO_PAST_PLAYS = 15,
  PCO_PAST_PLIES = 2,
  PCO_PAST_ROLLOUTS = 1000,
  // About how many tiles a turn takes from the bag.
  PCO_TILES_PER_TURN = 6,
};

typedef struct PcoArm {
  char name[PCO_NAME_SIZE];
  // Its own thread-seconds a play and threads; 0 for the run's and for one.
  double budget;
  PlayChooserStrategy strategy;
} PcoArm;

// The fields of an arm that have no setting.
typedef struct PcoField {
  const char *key;
  size_t offset;
} PcoField;

#define PCO_FIELD(key, field) {key, offsetof(PcoArm, field)}
static const PcoField PCO_FIELDS[] = {
    PCO_FIELD("ts", budget),
    PCO_FIELD("infershare", strategy.sim_inference_share),
    PCO_FIELD("egtable", strategy.endgame_tt_fraction),
    PCO_FIELD("pegtable", strategy.peg_tt_fraction),
};

typedef struct PcoShared {
  const Config *config;
  const Game *base;
  // Shared by every worker, and read only once they run.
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
  int num_past;
  int64_t deadline_ns;
  atomic_int next_position;
  cpthread_mutex_t print_mutex;
} PcoShared;

typedef struct PcoChoice {
  double prior;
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

// A turn before a position: the game as it stood, and the play made.
typedef struct PcoTurn {
  Game *game;
  Move move;
} PcoTurn;

typedef struct PcoPosition {
  Game *game;
  // The last num_turns turns, oldest first.
  PcoTurn turns[PCO_MAX_PAST];
  int num_turns;
  // The tiles the opponent really kept from their last play.
  Rack kept;
} PcoPosition;

// What a worker sims with, besides the arms' choosers.
typedef struct PcoSim {
  ThreadControl *thread_control;
  SimResults *results;
  SimCtx *ctx;
} PcoSim;

// Sims plays with a fixed number of rollouts, for each of them or, adaptively,
// in all.
static void pco_simulate(const PcoShared *shared, PcoSim *sim, const Game *game,
                         const MoveList *plays, const Rack *known_rack,
                         int plies, uint64_t rollouts, bool for_each,
                         uint64_t seed) {
  const int num_plays = move_list_get_count(plays);
  thread_control_set_status(sim->thread_control, THREAD_CONTROL_STATUS_STARTED);
  Rack known_opp_rack;
  if (known_rack != NULL) {
    rack_copy(&known_opp_rack, known_rack);
  }
  SimArgs sim_args = {0};
  sim_args_fill(
      plies, plays, num_plays, known_rack != NULL ? &known_opp_rack : NULL,
      config_get_win_pcts(shared->config), NULL, sim->thread_control, game,
      /*sim_with_inference=*/false,
      /*use_heat_map=*/false, /*num_threads=*/1, /*print_interval=*/0,
      num_plays, 1, seed, for_each ? rollouts * (uint64_t)num_plays : rollouts,
      for_each ? rollouts : 1, 0.0, BAI_THRESHOLD_NONE,
      /*time_limit_seconds=*/0.0,
      for_each ? BAI_SAMPLING_RULE_ROUND_ROBIN : BAI_SAMPLING_RULE_TOP_TWO_IDS,
      /*cutoff=*/0.0, config_get_utility_w_winpct(shared->config),
      config_get_utility_w_spread(shared->config),
      config_get_utility_spread_scale(shared->config),
      /*use_margin_forecast=*/false, NULL, &sim_args);
  sim_args.finish_endgame = true;
  ErrorStack *error_stack = error_stack_create();
  simulate(&sim_args, &sim->ctx, sim->results, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
}

// The play of a turn before a position: the best static play, or by a short
// sim.
static void pco_choose_past_play(const PcoShared *shared, PcoSim *sim,
                                 Game *game, MoveList *move_list, bool with_sim,
                                 uint64_t seed, Move *move) {
  if (!with_sim) {
    move_copy(move, get_top_equity_move(game, move_list));
    return;
  }
  MoveList *candidates = move_list_create(PCO_PAST_PLAYS);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = candidates,
      .tiles_played_bv = NULL,
      .initial_tiles_bv = 0,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(candidates);
  if (move_list_get_count(candidates) == 1) {
    move_copy(move, move_list_get_move(candidates, 0));
  } else {
    pco_simulate(shared, sim, game, candidates, /*known_rack=*/NULL,
                 PCO_PAST_PLIES, PCO_PAST_ROLLOUTS, /*for_each=*/false, seed);
    move_copy(move, sim_results_get_best_move(sim->results));
  }
  move_list_destroy(candidates);
}

// Works out the tiles the opponent kept from the last turn's play.
static void pco_find_kept_tiles(PcoPosition *position) {
  const PcoTurn *turn = &position->turns[position->num_turns - 1];
  const Player *opponent =
      game_get_player(turn->game, game_get_player_on_turn_index(turn->game));
  rack_copy(&position->kept, player_get_rack(opponent));
  if (move_get_type(&turn->move) == GAME_EVENT_PASS) {
    return;
  }
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(&turn->move);
       tile_idx++) {
    const MachineLetter ml = move_get_tile(&turn->move, tile_idx);
    if (ml == PLAYED_THROUGH_MARKER &&
        move_get_type(&turn->move) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      continue;
    }
    rack_take_letter(&position->kept,
                     get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml);
  }
}

// Position position_index of the set: a game stopped once the bag holds at most
// a target drawn evenly from the range asked for. Top static plays start it,
// and short sims take over soon enough to have played the last num_past turns
// of most games.
static void pco_load_position(const PcoShared *shared, PcoSim *sim,
                              int position_index, PcoPosition *position) {
  Game *game = position->game;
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
    position->num_turns = 0;
    const int target = shared->min_bag + (int)(pco_mix(seed) % span);
    const int sim_from = target + shared->num_past * PCO_TILES_PER_TURN;
    while (!game_over(game) && bag_get_letters(game_get_bag(game)) > target) {
      if (shared->num_past > 0 && position->num_turns == shared->num_past) {
        const PcoTurn oldest = position->turns[0];
        for (int turn_idx = 1; turn_idx < shared->num_past; turn_idx++) {
          position->turns[turn_idx - 1] = position->turns[turn_idx];
        }
        position->turns[shared->num_past - 1] = oldest;
        position->num_turns--;
      }
      const int bag_letters = bag_get_letters(game_get_bag(game));
      Move move;
      pco_choose_past_play(shared, sim, game, move_list,
                           shared->num_past > 0 && bag_letters <= sim_from,
                           pco_mix(seed + (uint64_t)bag_letters), &move);
      if (shared->num_past > 0) {
        PcoTurn *turn = &position->turns[position->num_turns++];
        game_copy(turn->game, game);
        move_copy(&turn->move, &move);
      }
      play_move(&move, game, NULL);
    }
    found = !game_over(game) &&
            bag_get_letters(game_get_bag(game)) >= shared->min_bag;
  }
  if (position->num_turns > 0) {
    pco_find_kept_tiles(position);
  } else {
    rack_reset(&position->kept);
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

// Has an arm's chooser take part in the turns before the position, as one that
// played the whole game would have.
static void pco_tell_past(PlayChooser *chooser, PcoPosition *position,
                          ErrorStack *error_stack) {
  play_chooser_start_new_game(chooser);
  for (int turn_idx = 0; turn_idx < position->num_turns; turn_idx++) {
    // The opponent made the last play, and every second one before it.
    if ((position->num_turns - turn_idx) % 2 == 0) {
      continue;
    }
    const PcoTurn *turn = &position->turns[turn_idx];
    play_chooser_set_previous_move(chooser, turn->game, &turn->move);
    if (turn_idx + 1 < position->num_turns) {
      play_chooser_infer_without_choosing(
          chooser, position->turns[turn_idx + 1].game, error_stack);
      assert(error_stack_is_empty(error_stack));
    }
  }
}

static double pco_get_budget(const PcoShared *shared, const PcoArm *arm) {
  return arm->budget > 0.0 ? arm->budget : shared->budget;
}

static PlayChooser *pco_create_chooser(const PcoShared *shared, int arm_idx) {
  const PcoArm *arm = &shared->arms[arm_idx];
  PlayChooserStrategy strategy = arm->strategy;
  strategy.num_threads = strategy.num_threads > 0 ? strategy.num_threads : 1;
  strategy.fixed_seconds_per_move =
      pco_get_budget(shared, arm) / (double)strategy.num_threads;
  strategy.seed = 1 + (uint64_t)arm_idx;
  return play_chooser_create(&strategy);
}

typedef struct PcoArmRun {
  PlayChooserReport report;
  uint64_t movegens;
} PcoArmRun;

static void pco_shuffle_arms(int num_arms, int position_index, int *order) {
  for (int arm_idx = 0; arm_idx < num_arms; arm_idx++) {
    order[arm_idx] = arm_idx;
  }
  for (int arm_idx = num_arms - 1; arm_idx > 0; arm_idx--) {
    const int other =
        (int)(pco_mix((uint64_t)position_index * 64 + (uint64_t)arm_idx) %
              (uint64_t)(arm_idx + 1));
    const int swap = order[arm_idx];
    order[arm_idx] = order[other];
    order[other] = swap;
  }
}

static void pco_add_position(StringBuilder *line, const PcoPosition *position,
                             int position_index) {
  const Game *game = position->game;
  const int player_index = game_get_player_on_turn_index(game);
  string_builder_add_formatted_string(
      line, "PCO index=%d bag=%d spread=%d turns=%d", position_index,
      bag_get_letters(game_get_bag(game)),
      equity_to_int(player_get_score(game_get_player(game, player_index)) -
                    player_get_score(game_get_player(game, 1 - player_index))),
      position->num_turns);
  if (position->num_turns > 0) {
    const Move *last_move = &position->turns[position->num_turns - 1].move;
    string_builder_add_formatted_string(
        line, " kept=%d last=%s", rack_get_total_letters(&position->kept),
        move_get_type(last_move) == GAME_EVENT_TILE_PLACEMENT_MOVE ? "play"
        : move_get_type(last_move) == GAME_EVENT_EXCHANGE          ? "exchange"
                                                                   : "pass");
  }
  char *cgp = game_get_cgp(game, true);
  for (char *cursor = cgp; *cursor != '\0'; cursor++) {
    if (*cursor == ' ') {
      *cursor = '_';
    }
  }
  string_builder_add_formatted_string(line, " cgp=%s", cgp);
  free(cgp);
}

static void pco_add_report(StringBuilder *line, const PcoArmRun *run) {
  static const char *const eval_names[] = {
      [PLAY_CHOOSER_EVAL_STATIC] = "static",
      [PLAY_CHOOSER_EVAL_SIM] = "sim",
      [PLAY_CHOOSER_EVAL_ENDGAME] = "endgame",
      [PLAY_CHOOSER_EVAL_PEG] = "peg",
  };
  const PlayChooserReport *report = &run->report;
  string_builder_add_formatted_string(
      line,
      " eval=%s fell_back=%d planned=%.4f used=%.4f movegens=%llu ran_on=%d",
      eval_names[report->eval], report->fell_back, report->planned_seconds,
      report->used_seconds, (unsigned long long)run->movegens, report->ran_on);
  if (report->eval == PLAY_CHOOSER_EVAL_SIM) {
    string_builder_add_formatted_string(
        line,
        " inferred=%d steered=%d skipped=%d stopped=%d predicted=%.4f "
        "infer=%.4f simts=%.4f plays=%d plies=%d rollouts=%llu early=%d "
        "lamc=%d lamcs=%.4f rlamc=%d census=%d",
        report->inferred, report->steered, report->inference_skipped,
        report->inference_stopped, report->predicted_inference_seconds,
        report->inference_seconds, report->sim_thread_seconds,
        report->sim_plays, report->sim_plies,
        (unsigned long long)report->sim_rollouts, report->sim_stopped_early,
        report->used_lamc, report->lamc_seconds, report->used_rlamc,
        report->used_census);
  } else if (report->eval == PLAY_CHOOSER_EVAL_PEG) {
    string_builder_add_formatted_string(
        line, " stage=%d partial=%d cands=%d win=%.4f", report->peg_stages,
        report->peg_partial, report->peg_candidates, report->peg_win_pct);
  } else if (report->eval == PLAY_CHOOSER_EVAL_ENDGAME) {
    string_builder_add_formatted_string(
        line, " depth=%d solved=%d wonfirst=%d", report->endgame_depth,
        report->endgame_solved, report->endgame_won_first);
  }
}

static void *pco_worker(void *arg) {
  PcoShared *shared = arg;
  ErrorStack *error_stack = error_stack_create();
  PcoPosition position = {.game = game_duplicate(shared->base)};
  rack_set_dist_size_and_reset(&position.kept,
                               ld_get_size(game_get_ld(shared->base)));
  for (int turn_idx = 0; turn_idx < shared->num_past; turn_idx++) {
    position.turns[turn_idx].game = game_duplicate(shared->base);
  }
  MoveList *plays = move_list_create(PCO_MAX_CHOICES);
  PcoSim sim = {.thread_control = thread_control_create(),
                .results = sim_results_create(0.0)};
  PlayChooser *choosers[PCO_MAX_ARMS] = {NULL};
  while (shared->deadline_ns == 0 ||
         ctimer_monotonic_ns() < shared->deadline_ns) {
    const int position_index =
        shared->first + atomic_fetch_add(&shared->next_position, 1);
    if (position_index >= shared->first + shared->num_positions) {
      break;
    }
    pco_load_position(shared, &sim, position_index, &position);
    Game *game = position.game;
    PcoChoice choices[PCO_MAX_CHOICES];
    PcoArmRun runs[PCO_MAX_ARMS];
    int num_choices = 0;
    plays->count = 0;
    int order[PCO_MAX_ARMS];
    pco_shuffle_arms(shared->num_arms, position_index, order);
    for (int order_idx = 0; order_idx < shared->num_arms; order_idx++) {
      const int arm_idx = order[order_idx];
      if (choosers[arm_idx] == NULL) {
        choosers[arm_idx] = pco_create_chooser(shared, arm_idx);
      }
      PlayChooser *chooser = choosers[arm_idx];
      pco_tell_past(chooser, &position, error_stack);
      // Counts the generations, without a limit.
      MovegenBudget movegen_budget;
      movegen_budget_init(&movegen_budget, 0);
      (void)gen_set_movegen_budget(&movegen_budget);
      Move chosen;
      play_chooser_choose_move(chooser, game, &chosen, error_stack);
      (void)gen_set_movegen_budget(NULL);
      assert(error_stack_is_empty(error_stack));
      PcoArmRun *run = &runs[arm_idx];
      run->report = *play_chooser_get_report(chooser);
      run->movegens = movegen_budget_get_spent(&movegen_budget);
      choices[num_choices++] =
          (PcoChoice){0.0, arm_idx, pco_add_play(plays, &chosen)};
      const bool simmed = run->report.eval == PLAY_CHOOSER_EVAL_SIM &&
                          run->report.sim_rollouts > 0;
      for (int prior_idx = 0; simmed && prior_idx < shared->num_priors;
           prior_idx++) {
        const Move *move = pco_choose_with_prior(
            shared, game, play_chooser_get_sim_results(chooser),
            shared->priors[prior_idx]);
        choices[num_choices++] = (PcoChoice){shared->priors[prior_idx], arm_idx,
                                             pco_add_play(plays, move)};
      }
      if (run->report.eval != PLAY_CHOOSER_EVAL_SIM) {
        // Its table would keep its memory for as long as the chooser lives.
        play_chooser_destroy(chooser);
        choosers[arm_idx] = NULL;
      }
    }
    const int num_plays = move_list_get_count(plays);
    double wins[PCO_MAX_CHOICES] = {0};
    double utilities[PCO_MAX_CHOICES] = {0};
    const bool judged = num_plays > 1 && shared->judge_rollouts > 0;
    if (judged) {
      pco_simulate(shared, &sim, game, plays, &position.kept, MAX_PLIES,
                   (uint64_t)shared->judge_rollouts, /*for_each=*/true,
                   pco_mix(~(uint64_t)position_index));
      for (int play_idx = 0; play_idx < num_plays; play_idx++) {
        const SimmedPlay *play =
            sim_results_get_simmed_play(sim.results, play_idx);
        const int plays_idx = pco_add_play(plays, simmed_play_get_move(play));
        assert(move_list_get_count(plays) == num_plays);
        wins[plays_idx] = stat_get_mean(simmed_play_get_win_pct_stat(play));
        utilities[plays_idx] =
            stat_get_mean(simmed_play_get_utility_stat(play));
      }
    }
    StringBuilder *line = string_builder_create();
    pco_add_position(line, &position, position_index);
    string_builder_add_formatted_string(line, " judged=%d", judged);
    for (int choice_idx = 0; choice_idx < num_choices; choice_idx++) {
      const PcoChoice *choice = &choices[choice_idx];
      string_builder_add_formatted_string(
          line, " | arm=%s prior=%g play=%d jwin=%.6f jvalue=%.6f",
          shared->arms[choice->arm].name, choice->prior, choice->play_index,
          wins[choice->play_index], utilities[choice->play_index]);
      if (choice->prior == 0.0) {
        pco_add_report(line, &runs[choice->arm]);
      }
    }
    cpthread_mutex_lock(&shared->print_mutex);
    printf("%s\n", string_builder_peek(line));
    (void)fflush(stdout);
    cpthread_mutex_unlock(&shared->print_mutex);
    string_builder_destroy(line);
  }
  for (int arm_idx = 0; arm_idx < shared->num_arms; arm_idx++) {
    play_chooser_destroy(choosers[arm_idx]);
  }
  for (int turn_idx = 0; turn_idx < shared->num_past; turn_idx++) {
    game_destroy(position.turns[turn_idx].game);
  }
  sim_ctx_destroy(sim.ctx);
  sim_results_destroy(sim.results);
  thread_control_destroy(sim.thread_control);
  move_list_destroy(plays);
  game_destroy(position.game);
  error_stack_destroy(error_stack);
  return NULL;
}

// Every one of PlayChooser's own settings at auto.
static char *pco_get_auto_settings(void) {
  static const char *const names[NUMBER_OF_PLAY_CHOOSER_SETTINGS] = {
#define PCO_SETTING_NAME(token, name, kind, least, most) name,
      PLAY_CHOOSER_SETTINGS(PCO_SETTING_NAME)
#undef PCO_SETTING_NAME
  };
  StringBuilder *settings = string_builder_create();
  string_builder_add_string(settings, "set");
  for (int setting_idx = 0; setting_idx < NUMBER_OF_PLAY_CHOOSER_SETTINGS;
       setting_idx++) {
    string_builder_add_formatted_string(settings, " -%s auto",
                                        names[setting_idx]);
  }
  return string_builder_dump_and_destroy(settings, NULL);
}

// PlayChooser as it was at 68652cbb9: what later became a setting is off, and
// its inferences have no limit but the steering's.
static const char *const PCO_TODAY_SETTINGS =
    " -pcrlamc false -pclamc false -pcbook false -pcpegnested false "
    "-pcpegfirstwin false -pcpegpess false -pcpegall true -pcwinfirst false "
    "-pcstop false -pcoverrun false -pcsave false";

// Reads one arm (see PCO_ARMS above) through the settings of the first player.
static void pco_read_arm(Config *config, const char *text, PcoArm *arm) {
  (void)snprintf(arm->name, sizeof(arm->name), "%s", text);
  for (char *cursor = arm->name; *cursor != '\0'; cursor++) {
    if (*cursor == ' ') {
      *cursor = '_';
    }
  }
  char *auto_settings = pco_get_auto_settings();
  load_and_exec_config_or_die(config, auto_settings);
  free(auto_settings);
  StringBuilder *settings = string_builder_create();
  string_builder_add_string(settings, "set");
  double fields[sizeof(PCO_FIELDS) / sizeof(PCO_FIELDS[0])];
  const int num_fields = (int)(sizeof(PCO_FIELDS) / sizeof(PCO_FIELDS[0]));
  bool has_field[sizeof(PCO_FIELDS) / sizeof(PCO_FIELDS[0])] = {false};
  int num_threads = 1;
  bool is_today = false;
  StringSplitter *tokens = split_string_by_whitespace(text, true);
  for (int token_idx = 0;
       token_idx < string_splitter_get_number_of_items(tokens); token_idx++) {
    const char *token = string_splitter_get_item(tokens, token_idx);
    const char *equals = strchr(token, '=');
    int plays = 0;
    int plies = 0;
    int min_rollouts = 0;
    if (strings_equal(token, "today")) {
      is_today = true;
      string_builder_add_string(settings, PCO_TODAY_SETTINGS);
    } else if (equals == NULL) {
      char *end = NULL;
      plays = (int)strtol(token, &end, 10);
      assert(*end == ':');
      plies = (int)strtol(end + 1, &end, 10);
      if (*end == ':') {
        min_rollouts = (int)strtol(end + 1, &end, 10);
      }
      assert(*end == '\0');
      const char *const size_names[] = {"pcplays", "pcplies", "pcminrollouts"};
      const int sizes[] = {plays, plies, min_rollouts};
      for (int size_idx = 0; size_idx < 3; size_idx++) {
        if (sizes[size_idx] > 0) {
          string_builder_add_formatted_string(
              settings, " -%s %d", size_names[size_idx], sizes[size_idx]);
        }
      }
    } else if (has_prefix("pc", token)) {
      string_builder_add_formatted_string(
          settings, " -%.*s %s", (int)(equals - token), token, equals + 1);
    } else if (has_prefix("name=", token)) {
      (void)snprintf(arm->name, sizeof(arm->name), "%s", equals + 1);
    } else if (has_prefix("threads=", token)) {
      num_threads = (int)strtol(equals + 1, NULL, 10);
    } else {
      bool known = false;
      for (int field_idx = 0; field_idx < num_fields; field_idx++) {
        const char *key = PCO_FIELDS[field_idx].key;
        if (strlen(key) == (size_t)(equals - token) && has_prefix(key, token)) {
          fields[field_idx] = strtod(equals + 1, NULL);
          has_field[field_idx] = true;
          known = true;
        }
      }
      if (!known) {
        log_fatal("unknown part of an arm: %s", token);
      }
    }
  }
  string_splitter_destroy(tokens);
  load_and_exec_config_or_die(config, string_builder_peek(settings));
  string_builder_destroy(settings);
  config_fill_player_play_chooser_strategy(config, 0, &arm->strategy);
  arm->strategy.num_threads = num_threads;
  if (is_today) {
    arm->strategy.sim_inference_share = INFINITY;
  }
  for (int field_idx = 0; field_idx < num_fields; field_idx++) {
    if (has_field[field_idx]) {
      *(double *)((char *)arm + PCO_FIELDS[field_idx].offset) =
          fields[field_idx];
    }
  }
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
                                  .auto_tables = true,
                                  .auto_pool_shift = true};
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
      .judge_rollouts = pco_env_int("PCO_JUDGE", 3000),
      .num_past = pco_env_int("PCO_PAST", 4),
  };
  assert(shared.num_past <= PCO_MAX_PAST);
  const char *arms = getenv("PCO_ARMS");
  StringSplitter *arm_texts =
      split_string(arms ? arms : "15:2,15:4", ',', true);
  shared.num_arms = string_splitter_get_number_of_items(arm_texts);
  assert(shared.num_arms <= PCO_MAX_ARMS);
  for (int arm_idx = 0; arm_idx < shared.num_arms; arm_idx++) {
    pco_read_arm(config, string_splitter_get_item(arm_texts, arm_idx),
                 &shared.arms[arm_idx]);
  }
  string_splitter_destroy(arm_texts);
  const char *priors = getenv("PCO_PRIORS");
  const char *cursor = priors ? priors : "";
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
  const InferenceTemperatures *temperatures =
      shared.arms[0].strategy.sim_inference_args.temperatures[0];
  printf(
      "PCORUN lexicon=%s temperatures=%s ts=%g threads=%d past=%d judge=%d\n",
      kwg_get_name(player_get_kwg(game_get_player(shared.base, 0))),
      temperatures != NULL ? inference_temperatures_get_name(temperatures)
                           : "none",
      shared.budget, num_threads, shared.num_past, shared.judge_rollouts);
  cpthread_t threads[PCO_MAX_THREADS];
  for (int thread_idx = 0; thread_idx < num_threads; thread_idx++) {
    cpthread_create(&threads[thread_idx], pco_worker, &shared);
  }
  for (int thread_idx = 0; thread_idx < num_threads; thread_idx++) {
    cpthread_join(threads[thread_idx]);
  }
  config_destroy(config);
}
