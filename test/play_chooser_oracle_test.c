// Compares versions of PlayChooser on the same positions (on demand, pcoracle).
// At each position a chooser of every arm picks a play within the same time, in
// an order shuffled by position. Where the arms disagree, one large simulation
// values every play chosen: the same number of rollouts for each, on shared
// draws, played to the end of the game, so that no arm's own horizon is the
// measure. It draws the opponent's rack around the tiles they really kept, so
// that inferring them counts. Positions are the independent units.
//
// With 1 to 4 tiles in the bag, other judges take its place, given the same
// tiles: solve, a pre-endgame solve with a best-reply opponent (complete with 1
// tile, nested one deep over 8, 8, then 8 replies above); worst, the same with
// an opponent who finds the reply that hurts most (complete up to 2 tiles); and
// playout, deals of the unseen tiles that both sides play out by very short
// sims, then endgame solves. With an empty bag it is a long endgame solve.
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
//   PCO_JUDGES     which of solve, worst and playout judge (default all)
//   PCO_DEALS      the playout judge's deals (default 200)
//   PCO_JUDGE_SCALE    times the time limits of the solving judges (default 1)
//   PCO_JUDGE_THREADS  the threads of a solving judge (default 1)
//   PCO_CLOSE      1 to skip pre-endgames whose best play wins less than 5% or
//                  more than 95% by the solver's quick first pass over the 32
//                  best static plays, and to count only the others
//   PCO_EXCHANGES  1 for only positions whose last turn was an exchange
//   record=SLICES  (a field of an arm) sims run for this many times their time,
//                  recording what they show as they go, and every play that
//                  was the best along the way is judged. The arm's own choice
//                  is then the one at the end. It samples by the arm's stopping
//                  rule, so pcstop=false records an ordinary sim
//   PCO_STOPS      1 to judge only a recorded sim's own choice and the one it
//                  had when its stopping rule would have ended it
//   PCO_AT         also judge the plays a pre-endgame solve would have made
//                  had it stopped at these thread-seconds, separated by commas
//   PCO_PRIORS     also judge what each arm's sim would choose if a play's
//                  static equity counted as this many rollouts (default none)
//   clock=SECONDS  (a field of an arm) plays on a clock of this many seconds a
//                  side, sets its own time for each move, and starts from what
//                  it had left at a like point of a game in PCO_CLOCKS. Fields
//                  that start with rule. are its clock's rules
//   generations=1  (a field of an arm) has no time limit, but as many move
//                  generations as PlayChooser counts for its thread-seconds
//   PCO_CLOCKS     the file of PCOCLOCK lines that arms with a clock start from
//   PCO_GAMES      play this many whole games by short sims instead, and print
//                  a line that starts with PCOTURN for each of their turns.
//                  Arms with a clock then sit in for each side in turn, and
//                  spend their time while the same plays are made: a line that
//                  starts with PCOCLOCK gives what they had left at each turn
//   PCO_SECONDS    start no position after this long (default: no limit)
//   PCO_THREADS    positions at once, one thread each (default: every core)
//
// Each position prints a line that starts with PCO and holds KEY=VALUE pairs:
// first the position's, then after each " | " either an arm's choice (arm=) or
// a judge's value of one play (judge=).
#include "play_chooser_oracle_test.h"

#include "../src/compat/cpthread.h"
#include "../src/compat/cpthread_defs.h"
#include "../src/compat/ctime.h"
#include "../src/compat/memory_info.h"
#include "../src/def/bai_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/peg_defs.h"
#include "../src/def/play_chooser_setting_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/sim_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/endgame_results.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_timer.h"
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
#include "../src/ent/transposition_table.h"
#include "../src/ent/win_pct.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/endgame.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/move_gen_base.h"
#include "../src/impl/peg.h"
#include "../src/impl/play_chooser.h"
#include "../src/impl/rack_draw.h"
#include "../src/impl/simmer.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <limits.h>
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
  PCO_MAX_TIMES = 16,
  PCO_MAX_CHOICES = PCO_MAX_ARMS * (PCO_MAX_PRIORS + PCO_MAX_TIMES + 1),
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
  // The sims that play out the playout judge's deals.
  PCO_PLAYOUT_ROLLOUTS = 300,
  // The stages of a timed pre-endgame solve after its quick first pass, the
  // last of which solves for exact spreads.
  PCO_PEG_STAGES = 5,
  // The plays that tell whether a pre-endgame is close, and the share of the
  // orderings of the unseen tiles they are tried on with 3 or 4 in the bag.
  PCO_CLOSE_PLAYS = 32,
  PCO_CLOSE_STRIDE = 7,
  // The looks a recorded sim gets in a slice, and the most slices.
  PCO_CHECKS_PER_SLICE = 20,
  PCO_MAX_RECORDED_SLICES = 4,
  PCO_MAX_CHECKS = PCO_CHECKS_PER_SLICE * PCO_MAX_RECORDED_SLICES,
  // The plays that tell whether a game is decided.
  PCO_DECIDED_PLAYS = 15,
  // More turns than any game has.
  PCO_MAX_GAME_TURNS = 256,
  // A budget to read a sim's rate of move generations from.
  PCO_COUNTED_MOVEGENS = 1000000,
};

// PlayChooser's own rate for a pre-endgame solve.
static const double PCO_PEG_MOVEGENS_PER_THREAD_SECOND = 1.2e5;
// The thread-seconds of the solving judges.
static const double PCO_SOLVE_SECONDS = 600.0;
static const double PCO_SOLVE_SECONDS_LARGE_BAG = 2400.0;
static const double PCO_WORST_SECONDS = 300.0;
static const double PCO_ENDGAME_SECONDS = 120.0;
static const double PCO_PLAYOUT_ENDGAME_SECONDS = 0.25;
// The share of memory of a worker's endgame table, for the judges.
static const double PCO_JUDGE_TT_FRACTION = 0.02;
static const double PCO_CLOSE_MARGIN = 0.05;
// The margins and deltas of the stopping rules that a recorded sim is asked
// about.
static const double PCO_RECORDED_MARGINS[BAI_RECORDER_NUM_MARGINS] = {
    0.0, 0.001, 0.0025};
static const double PCO_RECORDED_DELTAS[BAI_RECORDER_NUM_DELTAS] = {0.01,
                                                                    0.001};

typedef struct PcoArm {
  char name[PCO_NAME_SIZE];
  // Its own thread-seconds a play and threads; 0 for the run's and for one.
  double budget;
  // The slices its sims are recorded for; 0: they are not.
  double recorded_slices;
  // The seconds a side of the clock it plays on, in place of a budget; 0: none.
  double clock_seconds;
  // If not 0, its budget is a limit of move generations, as many as PlayChooser
  // counts for its thread-seconds, and it has no time limit.
  double by_generations;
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
    PCO_FIELD("record", recorded_slices),
    PCO_FIELD("infershare", strategy.sim_inference_share),
    PCO_FIELD("egtable", strategy.endgame_tt_fraction),
    PCO_FIELD("pegtable", strategy.peg_tt_fraction),
    PCO_FIELD("clock", clock_seconds),
    PCO_FIELD("generations", by_generations),
    PCO_FIELD("rule.stopmargin", strategy.clock_rules.stop_margin),
    PCO_FIELD("rule.slices", strategy.clock_rules.overrun_slices),
    PCO_FIELD("rule.hard", strategy.clock_rules.sim_hard_z),
    PCO_FIELD("rule.latesims", strategy.clock_rules.late_sim_weight),
};

// What an arm had left of its clock when a turn of a recorded game began.
typedef struct PcoClockTurn {
  int arm;
  // The game and the side the arm sat in for.
  int sequence;
  int bag_letters;
  double seconds_left;
} PcoClockTurn;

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
  int num_games;
  int first;
  int min_bag;
  int max_bag;
  int judge_rollouts;
  const char *judges;
  int judge_deals;
  int judge_threads;
  double judge_scale;
  bool only_close;
  bool only_exchanges;
  double times[PCO_MAX_TIMES];
  int num_times;
  bool only_stops;
  int num_past;
  // From PCO_CLOCKS. The sequences are numbered from 0.
  PcoClockTurn *clock_turns;
  int num_clock_turns;
  int num_sequences;
  int64_t deadline_ns;
  atomic_int next_position;
  atomic_int num_judged_close;
  cpthread_mutex_t print_mutex;
} PcoShared;

// A play picked: by an arm, or by its sim with a prior, or by its pre-endgame
// solve had it stopped at at_seconds (0: at the end).
typedef struct PcoChoice {
  double prior;
  double at_seconds;
  int arm;
  int play_index;
} PcoChoice;

static int pco_env_int(const char *name, int fallback) {
  const char *value = getenv(name);
  return value ? (int)strtol(value, NULL, 10) : fallback;
}

static double pco_env_double(const char *name, double fallback) {
  const char *value = getenv(name);
  return value ? strtod(value, NULL) : fallback;
}

// Reads numbers separated by commas, and returns how many.
static int pco_env_doubles(const char *name, int most, double *numbers) {
  const char *value = getenv(name);
  const char *cursor = value ? value : "";
  int count = 0;
  while (*cursor != '\0') {
    char *end = NULL;
    assert(count < most);
    numbers[count++] = strtod(cursor, &end);
    cursor = *end == ',' ? end + 1 : end;
  }
  return count;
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

// What a worker sims and solves with, besides the arms' choosers.
typedef struct PcoSim {
  ThreadControl *thread_control;
  SimResults *results;
  SimCtx *ctx;
  EndgameCtx *endgame_ctx;
  EndgameResults *endgame_results;
  TranspositionTable *endgame_tt;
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
  // NOLINTNEXTLINE(readability-suspicious-call-argument)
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

// Fills plays with the best static plays, the best first.
static void pco_generate_best_plays(const Game *game, MoveList *plays) {
  const MoveGenArgs gen_args = {
      .game = game,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .move_list = plays,
      .tiles_played_bv = NULL,
      .initial_tiles_bv = 0,
  };
  generate_moves(&gen_args);
  move_list_sort_moves(plays);
}

// The play of a turn before a position or of a playout: by a short sim, or with
// no rollouts the best static play.
static void pco_choose_quick_play(const PcoShared *shared, PcoSim *sim,
                                  Game *game, MoveList *move_list,
                                  uint64_t rollouts, uint64_t seed,
                                  Move *move) {
  if (rollouts == 0) {
    move_copy(move, get_top_equity_move(game, move_list));
    return;
  }
  MoveList *candidates = move_list_create(PCO_PAST_PLAYS);
  pco_generate_best_plays(game, candidates);
  if (move_list_get_count(candidates) == 1) {
    move_copy(move, move_list_get_move(candidates, 0));
  } else {
    pco_simulate(shared, sim, game, candidates, /*known_rack=*/NULL,
                 PCO_PAST_PLIES, rollouts, /*for_each=*/false, seed);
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

// Plays move and records the turn as the position's last.
static void pco_play_turn(const PcoShared *shared, PcoPosition *position,
                          const Move *move) {
  if (shared->num_past > 0) {
    if (position->num_turns == shared->num_past) {
      const PcoTurn oldest = position->turns[0];
      for (int turn_idx = 1; turn_idx < shared->num_past; turn_idx++) {
        position->turns[turn_idx - 1] = position->turns[turn_idx];
      }
      position->turns[shared->num_past - 1] = oldest;
      position->num_turns--;
    }
    PcoTurn *turn = &position->turns[position->num_turns++];
    game_copy(turn->game, position->game);
    move_copy(&turn->move, move);
  }
  play_move(move, position->game, NULL);
}

// Position position_index of the set: a game stopped once the bag holds at most
// a target drawn evenly from the range asked for. Top static plays start it,
// and short sims take over soon enough to have played the last num_past turns
// of most games. A game stopped there never has an exchange for its last turn,
// since that leaves the bag as it was, so where one comes next, half of the
// positions are the one after it.
static void pco_load_position(const PcoShared *shared, PcoSim *sim,
                              int position_index, PcoPosition *position) {
  Game *game = position->game;
  MoveList *move_list = move_list_create(1);
  const uint64_t span =
      (uint64_t)shared->max_bag - (uint64_t)shared->min_bag + 1;
  bool found = false;
  for (uint64_t attempt = 0; !found; attempt++) {
    const uint64_t seed =
        pco_mix(((uint64_t)position_index << 24) + attempt + 1);
    game_reset(game);
    game_seed(game, seed);
    draw_starting_racks(game);
    position->num_turns = 0;
    const int target = shared->min_bag + (int)(pco_mix(seed) % span);
    const int sim_from = target + shared->num_past * PCO_TILES_PER_TURN;
    bool at_target = false;
    while (!at_target && !game_over(game)) {
      const int bag_letters = bag_get_letters(game_get_bag(game));
      at_target = bag_letters <= target;
      if (at_target && (bag_letters < (RACK_SIZE) ||
                        (!shared->only_exchanges && pco_mix(~seed) % 2 == 0))) {
        break;
      }
      const bool with_sim = shared->num_past > 0 && bag_letters <= sim_from;
      Move move;
      pco_choose_quick_play(shared, sim, game, move_list,
                            with_sim ? PCO_PAST_ROLLOUTS : 0,
                            pco_mix(seed + (uint64_t)bag_letters), &move);
      if (!at_target || move_get_type(&move) == GAME_EVENT_EXCHANGE) {
        pco_play_turn(shared, position, &move);
      }
    }
    found = !game_over(game) &&
            bag_get_letters(game_get_bag(game)) >= shared->min_bag &&
            (!shared->only_exchanges ||
             (position->num_turns > 0 &&
              move_get_type(&position->turns[position->num_turns - 1].move) ==
                  GAME_EVENT_EXCHANGE));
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

// A candidate of a pre-endgame solve, when it was finished at a stage.
typedef struct PcoPegEvent {
  Move move;
  double win_pct;
  double mean_spread;
  int64_t completed_ns;
  int stage;
  int order;
} PcoPegEvent;

typedef struct PcoPegRecord {
  cpthread_mutex_t mutex;
  PcoPegEvent *events;
  int count;
  int capacity;
} PcoPegRecord;

static void pco_peg_record_event(int stage_idx, int cand_rank, const Move *cand,
                                 double win_pct, double mean_spread,
                                 int scen_done __attribute__((unused)),
                                 int64_t completed_ns,
                                 bool reordered __attribute__((unused)),
                                 void *user_data) {
  PcoPegRecord *record = user_data;
  cpthread_mutex_lock(&record->mutex);
  if (record->count == record->capacity) {
    record->capacity = record->capacity > 0 ? 2 * record->capacity : 1024;
    record->events = realloc_or_die(
        record->events, sizeof(PcoPegEvent) * (size_t)record->capacity);
  }
  PcoPegEvent *event = &record->events[record->count++];
  move_copy(&event->move, cand);
  event->win_pct = win_pct;
  event->mean_spread = mean_spread;
  event->completed_ns = completed_ns;
  event->stage = stage_idx;
  event->order = cand_rank;
  cpthread_mutex_unlock(&record->mutex);
}

// Whether the solver ranks one candidate of a stage above another: by win%,
// then by spread where the stage knows it, then by the order they came in.
static bool pco_peg_event_is_better(const PcoPegEvent *event,
                                    const PcoPegEvent *other,
                                    bool knows_spreads) {
  const double tolerance = 1e-9;
  if (fabs(event->win_pct - other->win_pct) > tolerance) {
    return event->win_pct > other->win_pct;
  }
  if (knows_spreads && event->mean_spread != other->mean_spread) {
    return event->mean_spread > other->mean_spread;
  }
  return event->order < other->order;
}

// The play the recorded solve would have made had it stopped at stop_ns, or
// NULL if it had scored none. It keeps a stage it did not finish if that scored
// two candidates or more, and from the second stage of endgames on only if the
// play that led the stage before is one of them.
static const Move *pco_peg_get_play_at(const PcoPegRecord *record,
                                       bool first_win_stages, int64_t stop_ns) {
  const Move *leader = NULL;
  for (int stage = 0; stage <= PCO_PEG_STAGES; stage++) {
    const PcoPegEvent *best = NULL;
    int num_scored = 0;
    bool leader_scored = false;
    for (int event_idx = 0; event_idx < record->count; event_idx++) {
      const PcoPegEvent *event = &record->events[event_idx];
      if (event->stage != stage || event->completed_ns > stop_ns) {
        continue;
      }
      num_scored++;
      if (leader != NULL &&
          compare_moves_without_equity(&event->move, leader, true) == -1) {
        leader_scored = true;
      }
      if (best == NULL ||
          pco_peg_event_is_better(event, best,
                                  stage == 0 || stage == PCO_PEG_STAGES ||
                                      !first_win_stages)) {
        best = event;
      }
    }
    if (best == NULL || (stage > 0 && num_scored < 2) ||
        (stage > 1 && !leader_scored)) {
      break;
    }
    leader = &best->move;
  }
  return leader;
}

// A judge's value of one play, for the player on turn.
typedef struct PcoValue {
  double win;
  double utility;
  // Points, NAN if the judge does not work it out.
  double spread;
  // The stage or depth the judge got to, and whether it finished rather than
  // ran out of time.
  int depth;
  bool settled;
  bool known;
} PcoValue;

static double pco_get_utility(const PcoShared *shared, double win,
                              double spread) {
  return sim_utility_blend(win, double_to_equity(spread),
                           config_get_utility_w_winpct(shared->config),
                           config_get_utility_w_spread(shared->config),
                           config_get_utility_spread_scale(shared->config));
}

static PcoValue pco_get_final_value(const PcoShared *shared, double spread) {
  double win = 0.5;
  if (spread != 0.0) {
    win = spread > 0.0 ? 1.0 : 0.0;
  }
  return (PcoValue){.known = true,
                    .win = win,
                    .utility = pco_get_utility(shared, win, spread),
                    .spread = spread,
                    .settled = true};
}

static double pco_get_spread(const Game *game, int player_index) {
  return equity_to_double(
             player_get_score(game_get_player(game, player_index))) -
         equity_to_double(
             player_get_score(game_get_player(game, 1 - player_index)));
}

// The value to the player of a game that is over or whose bag is empty.
static PcoValue pco_solve_endgame(const PcoShared *shared, PcoSim *sim,
                                  const Game *game, int player_index,
                                  double seconds, int num_threads) {
  if (game_over(game)) {
    return pco_get_final_value(shared, pco_get_spread(game, player_index));
  }
  if (sim->endgame_tt == NULL) {
    sim->endgame_tt = transposition_table_create(PCO_JUDGE_TT_FRACTION);
  }
  thread_control_set_status(sim->thread_control, THREAD_CONTROL_STATUS_STARTED);
  EndgameArgs endgame_args = {0};
  endgame_args_fill(
      sim->thread_control, game, /*tt_fraction_of_mem=*/0.0, MAX_VARIANT_LENGTH,
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE, num_threads,
      /*use_heuristics=*/true, /*num_top_moves=*/1,
      /*per_ply_callback=*/NULL, /*per_ply_callback_data=*/NULL,
      /*before_search_callback=*/NULL, /*before_search_callback_data=*/NULL,
      /*per_root_move_callback=*/NULL, /*per_root_move_callback_data=*/NULL,
      DUAL_LEXICON_MODE_IGNORANT, /*forced_pass_bypass=*/true,
      /*incremental_movegen=*/true, /*disable_best_reply_shortcuts=*/false,
      /*enable_pv_display=*/false, /*soft_time_limit=*/seconds,
      /*hard_time_limit=*/seconds, /*seed=*/1,
      /*skip_word_pruning=*/false, sim->endgame_tt, /*max_workers=*/0,
      /*first_win=*/false, /*first_win_fallback_moves=*/0,
      /*use_initial_window=*/false, /*initial_alpha=*/0, /*initial_beta=*/0,
      ctimer_monotonic_ns() + (int64_t)(seconds * 1.0e9),
      /*actual_move=*/NULL, &endgame_args);
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&sim->endgame_ctx, &endgame_args, sim->endgame_results,
                error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  const int depth =
      endgame_results_get_depth(sim->endgame_results, ENDGAME_RESULT_BEST);
  const int player_on_turn_index = game_get_player_on_turn_index(game);
  const double spread_on_turn =
      pco_get_spread(game, player_on_turn_index) +
      (depth > 0 ? (double)endgame_results_get_value(sim->endgame_results,
                                                     ENDGAME_RESULT_BEST)
                 : 0.0);
  PcoValue value = pco_get_final_value(
      shared,
      player_on_turn_index == player_index ? spread_on_turn : -spread_on_turn);
  value.settled = depth >= MAX_VARIANT_LENGTH;
  value.depth = depth;
  return value;
}

static void pco_judge_by_endgame(const PcoShared *shared, PcoSim *sim,
                                 const Game *game, const MoveList *plays,
                                 PcoValue *values) {
  const int player_index = game_get_player_on_turn_index(game);
  for (int play_idx = 0; play_idx < move_list_get_count(plays); play_idx++) {
    Game *after = game_duplicate(game);
    play_move(move_list_get_move(plays, play_idx), after, NULL);
    values[play_idx] = pco_solve_endgame(
        shared, sim, after, player_index,
        PCO_ENDGAME_SECONDS * shared->judge_scale / shared->judge_threads,
        shared->judge_threads);
    game_destroy(after);
  }
}

// Plays every play out over the same deals of the tiles the player on turn does
// not know.
static void pco_judge_by_playouts(const PcoShared *shared, PcoSim *sim,
                                  const PcoPosition *position,
                                  const MoveList *plays, uint64_t seed,
                                  PcoValue *values) {
  const int player_index = game_get_player_on_turn_index(position->game);
  const int num_plays = move_list_get_count(plays);
  MoveList *move_list = move_list_create(1);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    values[play_idx] = (PcoValue){.known = true, .settled = true};
  }
  for (int deal_idx = 0; deal_idx < shared->judge_deals; deal_idx++) {
    const uint64_t deal_seed = pco_mix(seed + (uint64_t)deal_idx);
    for (int play_idx = 0; play_idx < num_plays; play_idx++) {
      Game *game = game_duplicate(position->game);
      return_rack_to_bag(game, 1 - player_index);
      game_seed(game, deal_seed);
      const bool dealt =
          draw_rack_from_bag(game, 1 - player_index, &position->kept);
      assert(dealt);
      draw_to_full_rack(game, 1 - player_index);
      play_move(move_list_get_move(plays, play_idx), game, NULL);
      for (uint64_t turn = 1;
           !game_over(game) && !bag_is_empty(game_get_bag(game)); turn++) {
        Move move;
        pco_choose_quick_play(shared, sim, game, move_list,
                              PCO_PLAYOUT_ROLLOUTS, pco_mix(deal_seed + turn),
                              &move);
        play_move(&move, game, NULL);
      }
      const PcoValue value =
          pco_solve_endgame(shared, sim, game, player_index,
                            PCO_PLAYOUT_ENDGAME_SECONDS, /*num_threads=*/1);
      values[play_idx].win += value.win / shared->judge_deals;
      values[play_idx].utility += value.utility / shared->judge_deals;
      values[play_idx].spread += value.spread / shared->judge_deals;
      // Here depth counts the endgames solved to the end.
      values[play_idx].depth += value.settled;
      game_destroy(game);
    }
  }
  move_list_destroy(move_list);
}

// A copy of the position in which the opponent holds only the tiles they kept,
// the rest of theirs back in the bag, as a pre-endgame solve told of them wants
// it.
static Game *pco_copy_with_kept_tiles(const PcoPosition *position) {
  Game *game = game_duplicate(position->game);
  const int opponent_index = 1 - game_get_player_on_turn_index(game);
  return_rack_to_bag(game, opponent_index);
  const bool drawn = draw_rack_from_bag(game, opponent_index, &position->kept);
  assert(drawn);
  return game;
}

// Values the plays by a pre-endgame solve of them alone, from the deepest stage
// that scored them all.
static void pco_judge_by_solve(const PcoShared *shared, PcoSim *sim,
                               const PcoPosition *position,
                               const MoveList *plays, bool worst_case,
                               PcoValue *values) {
  static const int complete_stages[] = {INT_MAX};
  static const int full_stages[PCO_PEG_STAGES] = {INT_MAX, INT_MAX, INT_MAX,
                                                  INT_MAX, INT_MAX};
  static const int nested_caps[] = {8, 8, 8};
  const int num_plays = move_list_get_count(plays);
  const int bag = bag_get_letters(game_get_bag(position->game));
  const bool complete = bag == 1 || (worst_case && bag == 2);
  double seconds = PCO_SOLVE_SECONDS;
  if (worst_case) {
    seconds = PCO_WORST_SECONDS;
  } else if (bag > 2) {
    seconds = PCO_SOLVE_SECONDS_LARGE_BAG;
  }
  if (sim->endgame_tt == NULL) {
    sim->endgame_tt = transposition_table_create(PCO_JUDGE_TT_FRACTION);
  }
  Game *game = pco_copy_with_kept_tiles(position);
  const Move *moves[PCO_MAX_CHOICES];
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    moves[play_idx] = move_list_get_move(plays, play_idx);
  }
  thread_control_set_status(sim->thread_control, THREAD_CONTROL_STATUS_STARTED);
  PcoPegRecord record = {0};
  cpthread_mutex_init(&record.mutex);
  PegArgs peg_args = {0};
  peg_args_fill(
      game, sim->thread_control, shared->judge_threads,
      seconds * shared->judge_scale / shared->judge_threads,
      /*max_stage=*/0, /*greedy_seed_only=*/false,
      complete ? complete_stages : full_stages, complete ? 1 : PCO_PEG_STAGES,
      /*inner_top_k=*/0, worst_case ? PEG_OPP_PESSIMISTIC : PEG_OPP_RATIONAL,
      /*scenario_stride=*/1, /*nested_enabled=*/true, /*nested_cand_cap=*/0,
      complete ? NULL : nested_caps, complete ? 0 : 3,
      /*nested_stride=*/complete ? 1 : 0, /*nested_strides_by_bag=*/NULL,
      /*nested_n_strides_by_bag=*/0,
      /*nested_emptier_ply_cap=*/complete ? PEG_EXHAUSTIVE_PLIES : 0,
      complete ? PEG_MAX_NEST_DEPTH : PEG_NESTED_DEFAULT_DEPTH,
      /*nested_score_actual=*/true, /*nested_pessimistic=*/worst_case,
      /*disable_best_reply_shortcuts=*/false, /*first_win=*/true,
      /*early_cutoff=*/false, /*opp_rack_known=*/true,
      /*first_win_intermediate=*/false, /*skip_noncutting_stages=*/false,
      /*final_stage_cutoff=*/false, /*eval_bag_order=*/NULL,
      /*eval_bag_order_len=*/0, /*limit_tiles_left=*/false,
      /*max_tiles_left=*/0, moves, num_plays, /*protect_moves=*/NULL,
      /*n_protect_moves=*/0, /*include_per_scenario=*/false,
      /*on_stage_start=*/NULL, pco_peg_record_event,
      /*on_scenario_done=*/NULL, &record, /*poll=*/NULL, sim->endgame_tt,
      /*checkpoint=*/NULL, /*resume=*/false, &peg_args);
  PegResult result = {0};
  ErrorStack *error_stack = error_stack_create();
  peg_solve(&peg_args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  peg_result_destroy(&result);
  game_destroy(game);

  const int last_stage = complete ? 1 : PCO_PEG_STAGES;
  for (int stage = last_stage; stage >= 0 && !values[0].known; stage--) {
    PcoValue stage_values[PCO_MAX_CHOICES] = {0};
    int num_scored = 0;
    for (int event_idx = 0; event_idx < record.count; event_idx++) {
      const PcoPegEvent *event = &record.events[event_idx];
      for (int play_idx = 0; event->stage == stage && play_idx < num_plays;
           play_idx++) {
        if (compare_moves_without_equity(&event->move, moves[play_idx], true) ==
            -1) {
          stage_values[play_idx] = (PcoValue){.known = true,
                                              .win = event->win_pct,
                                              .utility = NAN,
                                              .spread = NAN,
                                              .settled = stage > 0,
                                              .depth = stage};
          num_scored++;
        }
      }
    }
    if (num_scored == num_plays) {
      for (int play_idx = 0; play_idx < num_plays; play_idx++) {
        values[play_idx] = stage_values[play_idx];
      }
    }
  }
  free(record.events);
}

// Whether the best play wins neither almost never nor almost always, by the
// solver's quick first pass over the best static plays, which sets best_win.
static bool pco_is_close(PcoSim *sim, const PcoPosition *position,
                         double *best_win) {
  // Every play over every ordering would take minutes with 4 tiles in the bag.
  Game *game = pco_copy_with_kept_tiles(position);
  MoveList *best_plays = move_list_create(PCO_CLOSE_PLAYS);
  pco_generate_best_plays(game, best_plays);
  const Move *moves[PCO_CLOSE_PLAYS];
  const int num_moves = move_list_get_count(best_plays);
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    moves[move_idx] = move_list_get_move(best_plays, move_idx);
  }
  thread_control_set_status(sim->thread_control, THREAD_CONTROL_STATUS_STARTED);
  const int bag = bag_get_letters(game_get_bag(position->game));
  const PegArgs peg_args = {.game = game,
                            .scenario_stride = bag > 2 ? PCO_CLOSE_STRIDE : 1,
                            .only_moves = moves,
                            .n_only_moves = num_moves,
                            .thread_control = sim->thread_control,
                            .num_threads = 1,
                            .tt_fraction_of_mem = PEG_TT_FRACTION_NO_TABLE,
                            .greedy_seed_only = true,
                            .opp_rack_known = true};
  PegResult result = {0};
  ErrorStack *error_stack = error_stack_create();
  peg_solve(&peg_args, &result, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  *best_win = result.best_win;
  peg_result_destroy(&result);
  move_list_destroy(best_plays);
  game_destroy(game);
  return *best_win >= PCO_CLOSE_MARGIN && *best_win <= 1.0 - PCO_CLOSE_MARGIN;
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
  if (arm->clock_seconds > 0.0) {
    return arm->clock_seconds;
  }
  return arm->budget > 0.0 ? arm->budget : shared->budget;
}

// The most move generations an arm may make on a turn, 0 for no limit.
static uint64_t pco_get_movegen_limit(const PcoShared *shared,
                                      const PcoArm *arm, int bag_letters) {
  if (arm->by_generations == 0.0) {
    return 0;
  }
  double rate = PCO_PEG_MOVEGENS_PER_THREAD_SECOND;
  if (bag_letters > PEG_MAX_BAG) {
    MovegenBudget counted;
    movegen_budget_init(&counted, PCO_COUNTED_MOVEGENS);
    rate = (double)PCO_COUNTED_MOVEGENS /
           play_chooser_get_sim_thread_seconds(&arm->strategy, bag_letters, 0.0,
                                               &counted);
  }
  return (uint64_t)(pco_get_budget(shared, arm) * rate);
}

// Starts the clock of the player on turn with what the arm had left at the turn
// of a recorded game whose bag was the most like the game's. Every arm gets the
// same recorded game.
static void pco_start_clock(const PcoShared *shared, int arm_idx,
                            int position_index, const Game *game,
                            GameTimer *game_timer) {
  const double clock_seconds = shared->arms[arm_idx].clock_seconds;
  const int bag_letters = bag_get_letters(game_get_bag(game));
  const int sequence = (int)(pco_mix(~pco_mix((uint64_t)position_index)) %
                             (uint64_t)shared->num_sequences);
  const PcoClockTurn *nearest = NULL;
  for (int turn_idx = 0; turn_idx < shared->num_clock_turns; turn_idx++) {
    const PcoClockTurn *turn = &shared->clock_turns[turn_idx];
    if (turn->arm == arm_idx && turn->sequence == sequence &&
        (nearest == NULL || abs(turn->bag_letters - bag_letters) <
                                abs(nearest->bag_letters - bag_letters))) {
      nearest = turn;
    }
  }
  assert(nearest != NULL);
  const int player_index = game_get_player_on_turn_index(game);
  game_timer_reset(game_timer, clock_seconds);
  game_timer->seconds_used[player_index] =
      clock_seconds - nearest->seconds_left;
}

// A chooser for an arm. One with a clock goes by game_timer.
static PlayChooser *pco_create_chooser(const PcoShared *shared, int arm_idx,
                                       PcoPegRecord *record,
                                       BAIRecorder *recorder,
                                       GameTimer *game_timer) {
  const PcoArm *arm = &shared->arms[arm_idx];
  PlayChooserStrategy strategy = arm->strategy;
  strategy.num_threads = strategy.num_threads > 0 ? strategy.num_threads : 1;
  strategy.fixed_seconds_per_move =
      pco_get_budget(shared, arm) / (double)strategy.num_threads;
  if (arm->clock_seconds > 0.0) {
    strategy.fixed_seconds_per_move = 0.0;
    strategy.game_timer = game_timer;
  }
  if (arm->by_generations != 0.0) {
    assert(arm->clock_seconds <= 0.0 && arm->recorded_slices <= 0.0);
    strategy.fixed_seconds_per_move = 0.0;
  }
  strategy.seed = 1 + (uint64_t)arm_idx;
  strategy.peg_on_cand_done = pco_peg_record_event;
  strategy.peg_on_cand_done_data = record;
  if (arm->recorded_slices > 0.0) {
    assert(arm->recorded_slices <= PCO_MAX_RECORDED_SLICES);
    assert(arm->clock_seconds <= 0.0);
    strategy.sim_recorder = recorder;
    // The sim is only recorded if it may run on, if only for a moment.
    strategy.sim_recorder_extra_seconds =
        fmax((arm->recorded_slices - 1.0) * strategy.fixed_seconds_per_move,
             0.001);
  }
  return play_chooser_create(&strategy);
}

typedef struct PcoArmRun {
  PlayChooserReport report;
  uint64_t movegens;
  // What was left of the arm's clock when it began.
  double seconds_left;
  // Whether the record of a pre-endgame solve gives the play it chose.
  bool replayed;
} PcoArmRun;

// Starts a recorder's looks, evenly spaced from start_ns.
static void pco_start_recorder(BAIRecorder *recorder, BAICheck *checks,
                               int64_t start_ns, double slice_seconds) {
  *recorder = (BAIRecorder){
      .interval_ns =
          (int64_t)(slice_seconds / (double)PCO_CHECKS_PER_SLICE * 1.0e9),
      .checks = checks,
      .max_checks = PCO_MAX_CHECKS,
  };
  recorder->next_ns = start_ns + recorder->interval_ns;
  memcpy(recorder->margins, PCO_RECORDED_MARGINS, sizeof(recorder->margins));
  memcpy(recorder->deltas, PCO_RECORDED_DELTAS, sizeof(recorder->deltas));
}

// Adds what an arm's sim showed as it went to the line, and its best plays to
// plays: "checks=" and, for each look and separated by semicolons, the
// thread-seconds since the move began, the samples, the best play, the
// threshold's term, the least statistic by each margin, the lead over the
// closest rival by each margin and delta, and the least lead in errors.
static void pco_add_checks(StringBuilder *line, const BAIRecorder *recorder,
                           const SimResults *sim_results, int64_t start_ns,
                           double num_threads, MoveList *plays) {
  string_builder_add_string(line, " checks=");
  for (int check_idx = 0; check_idx < recorder->num_checks; check_idx++) {
    const BAICheck *check = &recorder->checks[check_idx];
    const SimmedPlay *best =
        sim_results_get_simmed_play(sim_results, check->best_arm);
    string_builder_add_formatted_string(
        line, "%s%.3f,%llu,%d,%.3f", check_idx > 0 ? ";" : "",
        (double)(check->time_ns - start_ns) * 1.0e-9 * num_threads,
        (unsigned long long)check->num_samples,
        pco_add_play(plays, simmed_play_get_move(best)), check->log_term);
    for (int margin_idx = 0; margin_idx < BAI_RECORDER_NUM_MARGINS;
         margin_idx++) {
      string_builder_add_formatted_string(line, ",%.3g",
                                          check->settled_z[margin_idx]);
    }
    for (int margin_idx = 0; margin_idx < BAI_RECORDER_NUM_MARGINS;
         margin_idx++) {
      for (int delta_idx = 0; delta_idx < BAI_RECORDER_NUM_DELTAS;
           delta_idx++) {
        string_builder_add_formatted_string(
            line, ",%.3g", check->hard_z[margin_idx][delta_idx]);
      }
    }
    string_builder_add_formatted_string(line, ",%.3g",
                                        check->least_lead_errors);
  }
}

// Adds what an arm's sim would have chosen had its stopping rule ended it to the
// line, and that play to plays: "at=" the thread-seconds it would have stopped
// at, 0 if it would not have.
static void pco_add_stop(const PcoShared *shared, StringBuilder *line,
                         const PcoArm *arm, const BAIRecorder *recorder,
                         const SimResults *sim_results, int64_t start_ns,
                         double num_threads, MoveList *plays) {
  string_builder_add_formatted_string(line, " | stop=1 by=%s ts=%g", arm->name,
                                      pco_get_budget(shared, arm));
  if (recorder->stop_ns == 0) {
    string_builder_add_string(line, " at=0");
    return;
  }
  const SimmedPlay *best =
      sim_results_get_simmed_play(sim_results, recorder->stop_arm);
  string_builder_add_formatted_string(
      line, " at=%.3f play=%d",
      (double)(recorder->stop_ns - start_ns) * 1.0e-9 * num_threads,
      pco_add_play(plays, simmed_play_get_move(best)));
}

// Whether the game is decided by the win% table (see
// play_chooser_game_is_decided).
static bool pco_game_is_decided(const PlayChooserStrategy *strategy,
                                const Game *game) {
  MoveList *best_plays = move_list_create(PCO_DECIDED_PLAYS);
  pco_generate_best_plays(game, best_plays);
  const bool is_decided =
      play_chooser_game_is_decided(strategy, game, best_plays);
  move_list_destroy(best_plays);
  return is_decided;
}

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
    const game_event_t last_type =
        move_get_type(&position->turns[position->num_turns - 1].move);
    const char *last_name = "pass";
    if (last_type == GAME_EVENT_TILE_PLACEMENT_MOVE) {
      last_name = "play";
    } else if (last_type == GAME_EVENT_EXCHANGE) {
      last_name = "exchange";
    }
    string_builder_add_formatted_string(line, " kept=%d last=%s",
                                        rack_get_total_letters(&position->kept),
                                        last_name);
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
  if (run->seconds_left > 0.0) {
    string_builder_add_formatted_string(line, " left=%.4f", run->seconds_left);
  }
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
        line, " stage=%d partial=%d cands=%d win=%.4f replayed=%d",
        report->peg_stages, report->peg_partial, report->peg_candidates,
        report->peg_win_pct, run->replayed);
  } else if (report->eval == PLAY_CHOOSER_EVAL_ENDGAME) {
    string_builder_add_formatted_string(
        line, " depth=%d solved=%d wonfirst=%d", report->endgame_depth,
        report->endgame_solved, report->endgame_won_first);
  }
}

typedef enum {
  PCO_JUDGE_SIM,
  PCO_JUDGE_SOLVE,
  PCO_JUDGE_WORST,
  PCO_JUDGE_PLAYOUT,
  PCO_JUDGE_ENDGAME,
  NUMBER_OF_PCO_JUDGES,
} pco_judge_t;

static const char *const PCO_JUDGE_NAMES[NUMBER_OF_PCO_JUDGES] = {
    [PCO_JUDGE_SIM] = "sim",         [PCO_JUDGE_SOLVE] = "solve",
    [PCO_JUDGE_WORST] = "worst",     [PCO_JUDGE_PLAYOUT] = "playout",
    [PCO_JUDGE_ENDGAME] = "endgame",
};

static bool pco_judge_applies(const PcoShared *shared, const Game *game,
                              pco_judge_t judge) {
  const int bag = bag_get_letters(game_get_bag(game));
  if (shared->judge_rollouts == 0) {
    return false;
  }
  if (bag == 0) {
    return judge == PCO_JUDGE_ENDGAME;
  }
  if (bag > PEG_MAX_BAG) {
    return judge == PCO_JUDGE_SIM;
  }
  return strstr(shared->judges, PCO_JUDGE_NAMES[judge]) != NULL;
}

// Runs one judge and adds its values to the line.
static void pco_judge(const PcoShared *shared, PcoSim *sim,
                      const PcoPosition *position, int position_index,
                      MoveList *plays, pco_judge_t judge, StringBuilder *line) {
  const int num_plays = move_list_get_count(plays);
  const uint64_t seed = pco_mix(~(uint64_t)position_index);
  PcoValue values[PCO_MAX_CHOICES] = {0};
  Timer timer;
  ctimer_start(&timer);
  switch (judge) {
  case PCO_JUDGE_SIM:
    pco_simulate(shared, sim, position->game, plays, &position->kept, MAX_PLIES,
                 (uint64_t)shared->judge_rollouts, /*for_each=*/true, seed);
    for (int play_idx = 0; play_idx < num_plays; play_idx++) {
      const SimmedPlay *play =
          sim_results_get_simmed_play(sim->results, play_idx);
      const int plays_idx = pco_add_play(plays, simmed_play_get_move(play));
      assert(move_list_get_count(plays) == num_plays);
      values[plays_idx] = (PcoValue){
          .known = true,
          .win = stat_get_mean(simmed_play_get_win_pct_stat(play)),
          .utility = stat_get_mean(simmed_play_get_utility_stat(play)),
          .spread = stat_get_mean(simmed_play_get_equity_stat(play)),
          .settled = true};
    }
    break;
  case PCO_JUDGE_SOLVE:
  case PCO_JUDGE_WORST:
    pco_judge_by_solve(shared, sim, position, plays, judge == PCO_JUDGE_WORST,
                       values);
    break;
  case PCO_JUDGE_PLAYOUT:
    pco_judge_by_playouts(shared, sim, position, plays, seed, values);
    break;
  case PCO_JUDGE_ENDGAME:
    pco_judge_by_endgame(shared, sim, position->game, plays, values);
    break;
  case NUMBER_OF_PCO_JUDGES:
    return;
  }
  const double seconds = ctimer_elapsed_seconds(&timer);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const PcoValue *value = &values[play_idx];
    string_builder_add_formatted_string(
        line,
        " | judge=%s play=%d known=%d jwin=%.6f jvalue=%.6f jspread=%.3f "
        "settled=%d depth=%d seconds=%.1f",
        PCO_JUDGE_NAMES[judge], play_idx, value->known, value->win,
        value->utility, value->spread, value->settled, value->depth, seconds);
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
                .results = sim_results_create(0.0),
                .endgame_results = endgame_results_create()};
  PcoPegRecord record = {0};
  cpthread_mutex_init(&record.mutex);
  BAICheck checks[PCO_MAX_CHECKS];
  while (shared->deadline_ns == 0 ||
         ctimer_monotonic_ns() < shared->deadline_ns) {
    const int position_index =
        shared->first + atomic_fetch_add(&shared->next_position, 1);
    if (shared->only_close
            ? atomic_load(&shared->num_judged_close) >= shared->num_positions
            : position_index >= shared->first + shared->num_positions) {
      break;
    }
    pco_load_position(shared, &sim, position_index, &position);
    Game *game = position.game;
    if (shared->only_close) {
      double best_win = 0.0;
      if (!pco_is_close(&sim, &position, &best_win)) {
        cpthread_mutex_lock(&shared->print_mutex);
        printf("PCOSKIP index=%d bag=%d win=%.4f\n", position_index,
               bag_get_letters(game_get_bag(game)), best_win);
        cpthread_mutex_unlock(&shared->print_mutex);
        continue;
      }
      atomic_fetch_add(&shared->num_judged_close, 1);
    }
    PcoChoice choices[PCO_MAX_CHOICES];
    PcoArmRun runs[PCO_MAX_ARMS];
    int num_choices = 0;
    plays->count = 0;
    int order[PCO_MAX_ARMS];
    pco_shuffle_arms(shared->num_arms, position_index, order);
    StringBuilder *traces = string_builder_create();
    for (int order_idx = 0; order_idx < shared->num_arms; order_idx++) {
      const int arm_idx = order[order_idx];
      BAIRecorder recorder;
      GameTimer game_timer;
      game_timer_reset(&game_timer, 0.0);
      PlayChooser *chooser = pco_create_chooser(shared, arm_idx, &record,
                                                &recorder, &game_timer);
      pco_tell_past(chooser, &position, error_stack);
      // Counts the generations, and limits them if the arm says so.
      MovegenBudget movegen_budget;
      movegen_budget_init(
          &movegen_budget,
          pco_get_movegen_limit(shared, &shared->arms[arm_idx],
                                bag_get_letters(game_get_bag(game))));
      (void)gen_set_movegen_budget(&movegen_budget);
      Move chosen;
      record.count = 0;
      const PcoArm *arm = &shared->arms[arm_idx];
      const double num_threads =
          arm->strategy.num_threads > 0 ? arm->strategy.num_threads : 1.0;
      const int64_t start_ns = ctimer_monotonic_ns();
      pco_start_recorder(&recorder, checks, start_ns,
                         pco_get_budget(shared, arm) / num_threads);
      double seconds_left = 0.0;
      if (arm->clock_seconds > 0.0) {
        const int player_index = game_get_player_on_turn_index(game);
        pco_start_clock(shared, arm_idx, position_index, game, &game_timer);
        seconds_left =
            game_timer_get_seconds_remaining(&game_timer, player_index);
        game_timer_start_turn(&game_timer, player_index);
      }
      play_chooser_choose_move(chooser, game, &chosen, error_stack);
      (void)gen_set_movegen_budget(NULL);
      assert(error_stack_is_empty(error_stack));
      PcoArmRun *run = &runs[arm_idx];
      run->report = *play_chooser_get_report(chooser);
      run->movegens = movegen_budget_get_spent(&movegen_budget);
      run->seconds_left = seconds_left;
      choices[num_choices++] =
          (PcoChoice){0.0, 0.0, arm_idx, pco_add_play(plays, &chosen)};
      if (run->report.eval == PLAY_CHOOSER_EVAL_PEG && !run->report.fell_back) {
        const Move *final_play =
            pco_peg_get_play_at(&record, run->report.peg_first_win, INT64_MAX);
        run->replayed =
            final_play != NULL &&
            compare_moves_without_equity(final_play, &chosen, true) == -1;
        for (int time_idx = 0; time_idx < shared->num_times; time_idx++) {
          const double at_seconds = shared->times[time_idx];
          if (at_seconds >= pco_get_budget(shared, arm)) {
            continue;
          }
          const Move *play = pco_peg_get_play_at(
              &record, run->report.peg_first_win,
              start_ns + (int64_t)(at_seconds / num_threads * 1.0e9));
          MoveList *static_list = move_list_create(1);
          choices[num_choices++] = (PcoChoice){
              0.0, at_seconds, arm_idx,
              pco_add_play(plays, play != NULL ? play
                                               : get_top_equity_move(
                                                     game, static_list))};
          move_list_destroy(static_list);
        }
      }
      const bool simmed = run->report.eval == PLAY_CHOOSER_EVAL_SIM &&
                          run->report.sim_rollouts > 0;
      if (simmed && arm->recorded_slices > 0.0 && shared->only_stops) {
        pco_add_stop(shared, traces, arm, &recorder,
                     play_chooser_get_sim_results(chooser), start_ns,
                     num_threads, plays);
      } else if (simmed && arm->recorded_slices > 0.0) {
        string_builder_add_formatted_string(
            traces, " | trace=%s ts=%g decided=%d", arm->name,
            pco_get_budget(shared, arm),
            pco_game_is_decided(&arm->strategy, game));
        pco_add_checks(traces, &recorder,
                       play_chooser_get_sim_results(chooser), start_ns,
                       num_threads, plays);
      }
      for (int prior_idx = 0; simmed && prior_idx < shared->num_priors;
           prior_idx++) {
        const Move *move = pco_choose_with_prior(
            shared, game, play_chooser_get_sim_results(chooser),
            shared->priors[prior_idx]);
        choices[num_choices++] = (PcoChoice){
            shared->priors[prior_idx], 0.0, arm_idx, pco_add_play(plays, move)};
      }
      // Kept, the arms' tables and censuses would take up the memory.
      play_chooser_destroy(chooser);
    }
    StringBuilder *line = string_builder_create();
    pco_add_position(line, &position, position_index);
    for (int choice_idx = 0; choice_idx < num_choices; choice_idx++) {
      const PcoChoice *choice = &choices[choice_idx];
      const PcoArm *arm = &shared->arms[choice->arm];
      string_builder_add_formatted_string(
          line, " | arm=%s ts=%g prior=%g play=%d", arm->name,
          choice->at_seconds > 0.0 ? choice->at_seconds
                                   : pco_get_budget(shared, arm),
          choice->prior, choice->play_index);
      if (choice->prior == 0.0 && choice->at_seconds == 0.0) {
        pco_add_report(line, &runs[choice->arm]);
      }
    }
    string_builder_add_string(line, string_builder_peek(traces));
    string_builder_destroy(traces);
    for (int judge = 0;
         move_list_get_count(plays) > 1 && judge < NUMBER_OF_PCO_JUDGES;
         judge++) {
      if (pco_judge_applies(shared, game, (pco_judge_t)judge)) {
        pco_judge(shared, &sim, &position, position_index, plays,
                  (pco_judge_t)judge, line);
      }
    }
    cpthread_mutex_lock(&shared->print_mutex);
    printf("%s\n", string_builder_peek(line));
    (void)fflush(stdout);
    cpthread_mutex_unlock(&shared->print_mutex);
    string_builder_destroy(line);
  }
  for (int turn_idx = 0; turn_idx < shared->num_past; turn_idx++) {
    game_destroy(position.turns[turn_idx].game);
  }
  free(record.events);
  transposition_table_destroy(sim.endgame_tt);
  endgame_results_destroy(sim.endgame_results);
  endgame_ctx_destroy(sim.endgame_ctx);
  sim_ctx_destroy(sim.ctx);
  sim_results_destroy(sim.results);
  thread_control_destroy(sim.thread_control);
  move_list_destroy(plays);
  game_destroy(position.game);
  error_stack_destroy(error_stack);
  return NULL;
}

static void pco_start_game(Game *game, uint64_t seed) {
  game_reset(game);
  game_seed(game, seed);
  draw_starting_racks(game);
}

static int pco_count_rack_letters(const Game *game) {
  return rack_get_total_letters(player_get_rack(game_get_player(game, 0))) +
         rack_get_total_letters(player_get_rack(game_get_player(game, 1)));
}

// Has an arm with a clock sit in for one side of a game played before, whose
// plays are made again whatever it picks, and adds what it had left at each of
// its turns to lines.
static void pco_spend_clock(const PcoShared *shared, int arm_idx,
                            int game_index, int player_index, uint64_t seed,
                            const Move *moves, int num_moves, Game *game,
                            Game *previous_game, StringBuilder *lines) {
  GameTimer game_timer;
  game_timer_reset(&game_timer, shared->arms[arm_idx].clock_seconds);
  PcoPegRecord record = {0};
  cpthread_mutex_init(&record.mutex);
  PlayChooser *chooser =
      pco_create_chooser(shared, arm_idx, &record, NULL, &game_timer);
  play_chooser_start_new_game(chooser);
  ErrorStack *error_stack = error_stack_create();
  pco_start_game(game, seed);
  for (int turn_idx = 0; turn_idx < num_moves; turn_idx++) {
    if (game_get_player_on_turn_index(game) == player_index) {
      if (turn_idx > 0) {
        play_chooser_set_previous_move(chooser, previous_game,
                                       &moves[turn_idx - 1]);
      }
      const double seconds_left =
          game_timer_get_seconds_remaining(&game_timer, player_index);
      record.count = 0;
      Move chosen;
      game_timer_start_turn(&game_timer, player_index);
      play_chooser_choose_move(chooser, game, &chosen, error_stack);
      game_timer_end_turn(&game_timer);
      assert(error_stack_is_empty(error_stack));
      const PlayChooserReport *report = play_chooser_get_report(chooser);
      string_builder_add_formatted_string(
          lines,
          "PCOCLOCK arm=%s clock=%g game=%d player=%d turn=%d bag=%d "
          "racks=%d left=%.4f planned=%.4f used=%.4f eval=%d early=%d "
          "ran_on=%d\n",
          shared->arms[arm_idx].name, shared->arms[arm_idx].clock_seconds,
          game_index, player_index, turn_idx,
          bag_get_letters(game_get_bag(game)), pco_count_rack_letters(game),
          seconds_left, report->planned_seconds, report->used_seconds,
          (int)report->eval, report->sim_stopped_early, report->ran_on);
    }
    game_copy(previous_game, game);
    play_move(&moves[turn_idx], game, NULL);
  }
  assert(game_over(game));
  string_builder_add_formatted_string(
      lines,
      "PCOCLOCKEND arm=%s clock=%g game=%d player=%d left=%.4f over=%.4f\n",
      shared->arms[arm_idx].name, shared->arms[arm_idx].clock_seconds,
      game_index, player_index,
      game_timer_get_seconds_remaining(&game_timer, player_index),
      game_timer_get_overtime_seconds(&game_timer, player_index));
  error_stack_destroy(error_stack);
  free(record.events);
  play_chooser_destroy(chooser);
}

// Plays whole games by short sims, and prints what each turn began with, by
// which PlayChooser splits a clock.
static void *pco_game_worker(void *arg) {
  PcoShared *shared = arg;
  Game *previous_game = game_duplicate(shared->base);
  Move *moves = malloc_or_die(sizeof(Move) * PCO_MAX_GAME_TURNS);
  Game *game = game_duplicate(shared->base);
  MoveList *move_list = move_list_create(1);
  PcoSim sim = {.thread_control = thread_control_create(),
                .results = sim_results_create(0.0)};
  StringBuilder *lines = string_builder_create();
  while (true) {
    const int game_index = atomic_fetch_add(&shared->next_position, 1);
    if (game_index >= shared->num_games) {
      break;
    }
    const uint64_t seed =
        pco_mix(((uint64_t)(shared->first + game_index) << 24) + 1);
    pco_start_game(game, seed);
    string_builder_clear(lines);
    int num_moves = 0;
    for (; !game_over(game); num_moves++) {
      assert(num_moves < PCO_MAX_GAME_TURNS);
      const int player_index = game_get_player_on_turn_index(game);
      string_builder_add_formatted_string(
          lines,
          "PCOTURN game=%d turn=%d player=%d bag=%d racks=%d spread=%.0f "
          "decided=%d\n",
          shared->first + game_index, num_moves, player_index,
          bag_get_letters(game_get_bag(game)), pco_count_rack_letters(game),
          pco_get_spread(game, player_index),
          pco_game_is_decided(&shared->arms[0].strategy, game));
      pco_choose_quick_play(shared, &sim, game, move_list, PCO_PAST_ROLLOUTS,
                            pco_mix(seed + (uint64_t)num_moves),
                            &moves[num_moves]);
      play_move(&moves[num_moves], game, NULL);
    }
    for (int arm_idx = 0; arm_idx < shared->num_arms; arm_idx++) {
      for (int player_index = 0;
           shared->arms[arm_idx].clock_seconds > 0.0 && player_index < 2;
           player_index++) {
        pco_spend_clock(shared, arm_idx, shared->first + game_index,
                        player_index, seed, moves, num_moves, game,
                        previous_game, lines);
      }
    }
    cpthread_mutex_lock(&shared->print_mutex);
    printf("%s", string_builder_peek(lines));
    (void)fflush(stdout);
    cpthread_mutex_unlock(&shared->print_mutex);
  }
  string_builder_destroy(lines);
  sim_ctx_destroy(sim.ctx);
  sim_results_destroy(sim.results);
  thread_control_destroy(sim.thread_control);
  move_list_destroy(move_list);
  free(moves);
  game_destroy(previous_game);
  game_destroy(game);
  return NULL;
}

// Reads the PCOCLOCK lines of the arms of this run.
static void pco_read_clocks(PcoShared *shared, const char *filename) {
  ErrorStack *error_stack = error_stack_create();
  char *text = get_string_from_file(filename, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  StringSplitter *lines = split_string_by_newline(text, true);
  free(text);
  const int num_lines = string_splitter_get_number_of_items(lines);
  shared->clock_turns =
      malloc_or_die(sizeof(PcoClockTurn) * (size_t)(num_lines + 1));
  int first_game = INT_MAX;
  int last_game = 0;
  for (int line_idx = 0; line_idx < num_lines; line_idx++) {
    char name[PCO_NAME_SIZE];
    int game_index = 0;
    int player_index = 0;
    double clock_seconds = 0.0;
    PcoClockTurn turn = {.arm = -1};
    // NOLINTNEXTLINE(cert-err34-c)
    if (sscanf(string_splitter_get_item(lines, line_idx),
               "PCOCLOCK arm=%127s clock=%lf game=%d player=%d turn=%*d "
               "bag=%d racks=%*d left=%lf",
               name, &clock_seconds, &game_index, &player_index,
               &turn.bag_letters, &turn.seconds_left) != 6) {
      continue;
    }
    for (int arm_idx = 0; arm_idx < shared->num_arms; arm_idx++) {
      if (strings_equal(shared->arms[arm_idx].name, name) &&
          fabs(shared->arms[arm_idx].clock_seconds - clock_seconds) < 1.0e-3) {
        turn.arm = arm_idx;
      }
    }
    if (turn.arm < 0) {
      continue;
    }
    turn.sequence = game_index * 2 + player_index;
    first_game = game_index < first_game ? game_index : first_game;
    last_game = game_index > last_game ? game_index : last_game;
    shared->clock_turns[shared->num_clock_turns++] = turn;
  }
  string_splitter_destroy(lines);
  assert(shared->num_clock_turns > 0);
  for (int turn_idx = 0; turn_idx < shared->num_clock_turns; turn_idx++) {
    shared->clock_turns[turn_idx].sequence -= first_game * 2;
  }
  shared->num_sequences = (last_game - first_game + 1) * 2;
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

  const char *judges = getenv("PCO_JUDGES");
  PcoShared shared = {
      .config = config,
      .base = config_get_game(config),
      .budget = pco_env_double("PCO_BUDGET", 1.0),
      .num_positions = pco_env_int("PCO_POSITIONS", 120),
      .num_games = pco_env_int("PCO_GAMES", 0),
      .first = pco_env_int("PCO_FIRST", 0),
      .min_bag = pco_env_int("PCO_MIN_BAG", 5),
      .max_bag = pco_env_int("PCO_MAX_BAG", 86),
      .judge_rollouts = pco_env_int("PCO_JUDGE", 3000),
      .judges = judges ? judges : "solve,worst,playout",
      .judge_deals = pco_env_int("PCO_DEALS", 200),
      .judge_threads = pco_env_int("PCO_JUDGE_THREADS", 1),
      .judge_scale = pco_env_double("PCO_JUDGE_SCALE", 1.0),
      .only_close = pco_env_int("PCO_CLOSE", 0) != 0,
      .only_exchanges = pco_env_int("PCO_EXCHANGES", 0) != 0,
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
  shared.num_priors =
      pco_env_doubles("PCO_PRIORS", PCO_MAX_PRIORS, shared.priors);
  shared.num_times = pco_env_doubles("PCO_AT", PCO_MAX_TIMES, shared.times);
  shared.only_stops = pco_env_int("PCO_STOPS", 0) != 0;
  const char *clocks = getenv("PCO_CLOCKS");
  if (clocks != NULL) {
    pco_read_clocks(&shared, clocks);
  }
  const int seconds = pco_env_int("PCO_SECONDS", 0);
  if (seconds > 0) {
    shared.deadline_ns = ctimer_monotonic_ns() + (int64_t)seconds * 1000000000;
  }
  atomic_init(&shared.next_position, 0);
  atomic_init(&shared.num_judged_close, 0);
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
    cpthread_create(&threads[thread_idx],
                    shared.num_games > 0 ? pco_game_worker : pco_worker,
                    &shared);
  }
  for (int thread_idx = 0; thread_idx < num_threads; thread_idx++) {
    cpthread_join(threads[thread_idx]);
  }
  free(shared.clock_turns);
  config_destroy(config);
}
