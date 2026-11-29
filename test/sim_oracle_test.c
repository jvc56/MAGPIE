// Research only (lab/eqnet): simoracle scores several players' move choices
// against an oracle made of nested simulations.
//
// Positions come from games between two copies of a simulating player (the
// config's sim settings). At each sampled turn with tiles in the bag, these
// players choose a move:
//   static       static equity with the lexicon's own adjustment table
//   static_t     static equity with the table EQNET_TABLE
//   static_tn    the same, reranked by the net EQNET_WEIGHTS
//   sim<k>       the simulating player, seed k (EQNET_SIM_SEEDS of them)
//   simt<k>      the same simulation and seed with EQNET_TABLE as both
//                players' table, which its rollouts then use
// The oracle values every distinct move chosen, and static's next two moves:
// EQNET_SAMPLES rollouts each, with the same seeds for every move. A rollout
// redraws the opponent's rack, plays the move, has the simulating player
// choose each of the next EQNET_ORACLE_PLIES moves, and then plays static
// moves: two more if the position had more than EQNET_END_BAG tiles in the
// bag, with each side's last leave added as a simulation does, and otherwise
// to the end of the game, solving the endgame EQNET_ENDGAME_PLIES deep once
// the bag is empty.
//
// Lines written to EQNET_OUT:
//   P  position, game, turn, bag, mover's margin, number of oracle moves
//   K  position, player, index of its move among the oracle moves
//   C  position, index, score, static equity (own table), then the move,
//      then "V" and each rollout's spread change for the mover in points
//      (with the leave terms, to three decimals)
// A position where every player chose the same move has one C line without
// values.
//
// Environment: EQNET_OUT, EQNET_POSITIONS (100), EQNET_SEED (1),
// EQNET_STRIDE (4: every this-many-th turn), EQNET_SAMPLES (128),
// EQNET_SIM_SEEDS (2), EQNET_ORACLE_PLIES (2), EQNET_END_BAG (14),
// EQNET_ENDGAME_PLIES (2), EQNET_TABLE, EQNET_WEIGHTS, EQNET_SET (settings
// appended to the config, such as the sim's size).
//
// To stand in for a clocked player by its work: EQNET_PLAYER_ITERATIONS, when
// above 0, makes sim<k> and simt<k> the timed play chooser's simulation run
// to that many iterations (top-two sampling, at least 30 iterations a play,
// no stopping rule); the games and the oracle's nested simulations keep the
// config's own. EQNET_MIN_BAG (1) leaves out positions with fewer tiles in
// the bag, where the play chooser solves instead of simulating, and
// EQNET_MAX_BAG those with more.
// EQNET_ORACLE_STATIC=0 leaves the static players and static's best moves
// out. EQNET_ROLLOUT_NET=1 adds simn<k>: the simulation with the table and
// with the net choosing its rollout plies (both players given the net), at
// the same iterations; EQNET_NET_ITERATIONS, when above 0, adds simf<k>: the
// same at that many iterations, for the comparison at a fixed clock. The
// summary line on stderr gives each kind's iterations per CPU-second.
// Each C line then also has "W" and each rollout's win probability for
// the mover: the result at the end of the game, or the win-probability
// table's value where the rollout stops.

#include "sim_oracle_test.h"

#include "../src/def/game_history_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/players_data_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/bai_defs.h"
#include "../src/def/thread_control_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/endgame_results.h"
#include "../src/ent/eqnet.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/peg_adjust.h"
#include "../src/ent/player.h"
#include "../src/ent/players_data.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/transposition_table.h"
#include "../src/ent/win_pct.h"
#include "../src/impl/config.h"
#include "../src/impl/endgame.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/simmer.h"
#include "../src/str/move_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
  SIM_ORACLE_MAX_SIM_SEEDS = 8,
  SIM_ORACLE_STATIC_MOVES = 3,
  // Static's three best, three static players and four simulations a seed.
  SIM_ORACLE_MAX_MOVES = SIM_ORACLE_STATIC_MOVES + 3 +
                         (4 * SIM_ORACLE_MAX_SIM_SEEDS),
  SIM_ORACLE_SIM_KINDS = 4,
  SIM_ORACLE_MAX_TURNS = 80,
  SIM_ORACLE_TAIL_PLIES = 2,
  SIM_ORACLE_NAME_LENGTH = 16,
};

typedef struct SimOracle {
  Config *config;
  Game *game;
  Game *work;
  MoveList *best;
  // The simulating player's candidates, results and context, for the picks
  // and games, and separately for the oracle's nested simulations.
  MoveList *sim_moves;
  SimResults *sim_results;
  SimCtx *sim_ctx;
  MoveList *nested_moves;
  SimResults *nested_results;
  SimCtx *nested_ctx;
  ErrorStack *errors;
  EndgameCtx *endgame_ctx;
  EndgameResults *endgame_results;
  TranspositionTable *endgame_tt;
  PegAdjust *own_tables[2];
  PegAdjust *table;
  EqNet *eqnet;
  int oracle_plies;
  int end_bag;
  int endgame_plies;
  // The iterations of the players' simulations, or 0 for the config's own.
  int player_iterations;
  long player_sim_iterations_run;
  long player_sims_run;
  // For the next player simulation: its kind (0 own table, 1 the table, 2
  // table and net in the rollouts, 3 the same at net_iterations), whether
  // its rollouts use the net, and its iterations when above 0.
  int sim_kind;
  bool sim_rerank_rollout;
  int sim_iterations;
  double kind_cpu_seconds[SIM_ORACLE_SIM_KINDS];
  long kind_iterations[SIM_ORACLE_SIM_KINDS];
} SimOracle;

typedef enum {
  SIM_ORACLE_SIM_GAME,
  SIM_ORACLE_SIM_NESTED,
  SIM_ORACLE_SIM_PLAYER,
} sim_oracle_sim_t;

static int sim_oracle_env_int(const char *name, int fallback) {
  const char *text = getenv(name);
  return text != NULL && text[0] != '\0' ? (int)strtol(text, NULL, 10)
                                         : fallback;
}

static bool sim_oracle_same_move(const Move *first, const Move *second) {
  if (move_get_type(first) != move_get_type(second) ||
      move_get_tiles_length(first) != move_get_tiles_length(second) ||
      move_get_tiles_played(first) != move_get_tiles_played(second)) {
    return false;
  }
  if (move_get_type(first) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
      (move_get_dir(first) != move_get_dir(second) ||
       move_get_row_start(first) != move_get_row_start(second) ||
       move_get_col_start(first) != move_get_col_start(second))) {
    return false;
  }
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(first); tile_idx++) {
    if (move_get_tile(first, tile_idx) != move_get_tile(second, tile_idx)) {
      return false;
    }
  }
  return true;
}

// Gives both players of game the table, or their own when table is NULL.
static void sim_oracle_set_table(const SimOracle *oracle, const Game *game,
                                 PegAdjust *table) {
  PlayersData *players_data = config_get_players_data(oracle->config);
  for (int player_index = 0; player_index < 2; player_index++) {
    players_data_set_data(players_data, PLAYERS_DATA_TYPE_PEG_ADJUST,
                          player_index,
                          table != NULL ? table
                                        : oracle->own_tables[player_index]);
    player_update(players_data, game_get_player(game, player_index));
  }
}

// The simulating player's move in game for the player on turn.
static const Move *sim_oracle_sim_move(SimOracle *oracle, Game *game,
                                       sim_oracle_sim_t sim_type,
                                       uint64_t seed) {
  const bool nested = sim_type == SIM_ORACLE_SIM_NESTED;
  SimArgs args;
  config_fill_sim_args(oracle->config, NULL, NULL, NULL, NULL, &args);
  MoveList *move_list = nested ? oracle->nested_moves : oracle->sim_moves;
  args.game = game;
  args.move_list = move_list;
  args.seed = seed;
  args.use_inference = false;
  args.num_threads = 1;
  args.bai_options.num_threads = 1;
  const bool budgeted =
      sim_type == SIM_ORACLE_SIM_PLAYER && oracle->player_iterations > 0;
  if (budgeted) {
    // As play_chooser.c runs its simulation, with work in place of time.
    args.bai_options.sample_limit =
        (uint64_t)(oracle->sim_iterations > 0 ? oracle->sim_iterations
                                               : oracle->player_iterations);
    // As the play chooser, whose sims do not use the census.
    args.use_census_rollout = false;
    args.census_rollout_auto = false;
    args.rerank_rollout = oracle->sim_rerank_rollout;
    args.bai_options.sample_minimum = 30;
    args.bai_options.sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS;
    args.bai_options.threshold = BAI_THRESHOLD_NONE;
    args.bai_options.time_limit_seconds = 0;
  }
  bool simulated = false;
  const clock_t started = clock();
  const Move *move = get_top_simming_move(
      game, move_list, &args,
      nested ? &oracle->nested_ctx : &oracle->sim_ctx,
      nested ? oracle->nested_results : oracle->sim_results, &simulated,
      oracle->errors);
  if (!error_stack_is_empty(oracle->errors)) {
    error_stack_print_and_reset(oracle->errors);
    log_fatal("simoracle: a simulation failed");
  }
  if (budgeted && simulated) {
    const long iterations =
        (long)sim_results_get_iteration_count(oracle->sim_results);
    oracle->player_sims_run++;
    oracle->player_sim_iterations_run += iterations;
    oracle->kind_iterations[oracle->sim_kind] += iterations;
    oracle->kind_cpu_seconds[oracle->sim_kind] +=
        (double)(clock() - started) / (double)CLOCKS_PER_SEC;
  }
  return move;
}

// The spread the endgame solver reaches for player_index from game, whose
// bag is empty.
static int sim_oracle_solve_endgame(SimOracle *oracle, const Game *game,
                                    int player_index, uint64_t seed) {
  ThreadControl *thread_control = thread_control_create();
  thread_control_set_status(thread_control, THREAD_CONTROL_STATUS_STARTED);
  EndgameArgs endgame_args;
  endgame_args_fill(
      thread_control, game, /*tt_fraction_of_mem=*/0.0, oracle->endgame_plies,
      DEFAULT_INITIAL_SMALL_MOVE_ARENA_SIZE, /*num_threads=*/1,
      /*use_heuristics=*/true, /*num_top_moves=*/1,
      /*per_ply_callback=*/NULL, /*per_ply_callback_data=*/NULL,
      /*before_search_callback=*/NULL, /*before_search_callback_data=*/NULL,
      /*per_root_move_callback=*/NULL, /*per_root_move_callback_data=*/NULL,
      DUAL_LEXICON_MODE_IGNORANT, /*forced_pass_bypass=*/true,
      /*incremental_movegen=*/true, /*disable_best_reply_shortcuts=*/false,
      /*enable_pv_display=*/false, /*soft_time_limit=*/0.0,
      /*hard_time_limit=*/0.0, seed, /*skip_word_pruning=*/false,
      oracle->endgame_tt, /*max_workers=*/0, /*first_win=*/false,
      /*first_win_fallback_moves=*/0, /*use_initial_window=*/false,
      /*initial_alpha=*/0, /*initial_beta=*/0, /*external_deadline_ns=*/0,
      /*actual_move=*/NULL, &endgame_args);
  endgame_solve_inline(&oracle->endgame_ctx, &endgame_args,
                       oracle->endgame_results);
  thread_control_destroy(thread_control);
  const int solver_spread = endgame_results_get_spread(
      oracle->endgame_results, ENDGAME_RESULT_BEST, game);
  return game_get_player_on_turn_index(game) == player_index ? solver_spread
                                                             : -solver_spread;
}

static int sim_oracle_spread(const Game *game, int player_index) {
  return equity_to_int(
             player_get_score(game_get_player(game, player_index))) -
         equity_to_int(
             player_get_score(game_get_player(game, 1 - player_index)));
}

// The value in points of the tiles the player on turn keeps after move.
static double sim_oracle_leave_value(const Game *game, const Move *move) {
  if (move_get_type(move) == GAME_EVENT_PASS) {
    return 0;
  }
  const Player *player =
      game_get_player(game, game_get_player_on_turn_index(game));
  Rack leave;
  rack_set_dist_size_and_reset(&leave, ld_get_size(game_get_ld(game)));
  get_leave_for_move(move, game, &leave);
  return (double)klv_get_leave_value(player_get_klv(player), &leave) / 1000.0;
}

// One oracle rollout of move for the player on turn in root: the mover's
// spread change, with the leave terms where the rollout stops before the end
// of the game.
static double sim_oracle_rollout(SimOracle *oracle, const Game *root,
                                 const Move *move, uint64_t seed,
                                 double *win) {
  Game *work = oracle->work;
  const int mover = game_get_player_on_turn_index(root);
  const int root_bag = bag_get_letters(game_get_bag(root));
  const bool to_end = root_bag <= oracle->end_bag;
  const int spread_before = sim_oracle_spread(root, mover);
  game_copy(work, root);
  game_seed(work, seed);
  // The mover does not know the opponent's rack.
  return_rack_to_bag(work, 1 - mover);
  draw_to_full_rack(work, 1 - mover);
  double last_leave[2] = {0, 0};
  last_leave[mover] = sim_oracle_leave_value(work, move);
  play_move(move, work, NULL);
  int nested_plies = 0;
  int tail_plies = 0;
  while (!game_over(work)) {
    if (bag_get_letters(game_get_bag(work)) == 0 && oracle->endgame_plies > 0) {
      const int final_spread =
          sim_oracle_solve_endgame(oracle, work, mover, seed);
      *win = final_spread > 0 ? 1.0 : (final_spread == 0 ? 0.5 : 0.0);
      return (double)(final_spread - spread_before);
    }
    const Move *next = NULL;
    if (nested_plies < oracle->oracle_plies &&
        bag_get_letters(game_get_bag(work)) > 0) {
      next = sim_oracle_sim_move(oracle, work, SIM_ORACLE_SIM_NESTED,
                                 seed * UINT64_C(31) + (uint64_t)nested_plies);
      nested_plies++;
    } else if (!to_end && tail_plies >= SIM_ORACLE_TAIL_PLIES) {
      break;
    } else {
      next = get_top_equity_move(work, oracle->best);
      tail_plies++;
    }
    last_leave[game_get_player_on_turn_index(work)] =
        sim_oracle_leave_value(work, next);
    play_move(next, work, NULL);
  }
  const int final_spread = sim_oracle_spread(work, mover);
  double value = (double)(final_spread - spread_before);
  if (game_over(work)) {
    *win = final_spread > 0 ? 1.0 : (final_spread == 0 ? 0.5 : 0.0);
    return value;
  }
  value += last_leave[mover] - last_leave[1 - mover];
  // As the simmer values a rollout that stops early: the table's chance for
  // the player on turn at the spread with the leave terms.
  const int on_turn = game_get_player_on_turn_index(work);
  const double with_leaves = (double)spread_before + value;
  const int rounded =
      (int)(with_leaves + (with_leaves < 0 ? -0.5 : 0.5));
  const float on_turn_win = win_pct_get(
      config_get_win_pcts(oracle->config), on_turn == mover ? rounded : -rounded,
      (unsigned int)bag_get_letters(game_get_bag(work)),
      (unsigned int)rack_get_total_letters(
          player_get_rack(game_get_player(work, on_turn))),
      (unsigned int)rack_get_total_letters(
          player_get_rack(game_get_player(work, 1 - on_turn))));
  *win = on_turn == mover ? (double)on_turn_win : 1.0 - (double)on_turn_win;
  return value;
}

// Adds move to the oracle's moves unless it is there, and returns its index.
static int sim_oracle_add_move(Move *moves, int *count, const Move *move) {
  for (int idx = 0; idx < *count; idx++) {
    if (sim_oracle_same_move(&moves[idx], move)) {
      return idx;
    }
  }
  move_copy(&moves[*count], move);
  return (*count)++;
}

void test_sim_oracle(void) {
  const char *out_path = getenv("EQNET_OUT");
  const char *table_name = getenv("EQNET_TABLE");
  const char *weights_path = getenv("EQNET_WEIGHTS");
  if (out_path == NULL || table_name == NULL || weights_path == NULL) {
    log_fatal("simoracle: set EQNET_OUT, EQNET_TABLE and EQNET_WEIGHTS");
  }
  const int positions = sim_oracle_env_int("EQNET_POSITIONS", 100);
  const int samples = sim_oracle_env_int("EQNET_SAMPLES", 128);
  const int stride = sim_oracle_env_int("EQNET_STRIDE", 4);
  const int sim_seeds = sim_oracle_env_int("EQNET_SIM_SEEDS", 2);
  const uint64_t seed = (uint64_t)sim_oracle_env_int("EQNET_SEED", 1);
  const char *extra = getenv("EQNET_SET");
  if (sim_seeds < 1 || sim_seeds > SIM_ORACLE_MAX_SIM_SEEDS) {
    log_fatal("simoracle: EQNET_SIM_SEEDS must be from 1 to %d",
              SIM_ORACLE_MAX_SIM_SEEDS);
  }
  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-pat auto -threads 1 -plies 2 -numplays 15 -iterations 1000 "
      "-minplayiterations 30 -scondition none -savesettings false "
      "-autosavegcg false %s",
      extra != NULL ? extra : "");
  SimOracle oracle = {0};
  oracle.config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(
      oracle.config,
      "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0 -lex CSW24;");
  oracle.errors = error_stack_create();
  config_load_win_pcts(oracle.config, oracle.errors);
  assert(error_stack_is_empty(oracle.errors));
  oracle.game = config_get_game(oracle.config);
  oracle.work = game_duplicate(oracle.game);
  oracle.best = move_list_create(SIM_ORACLE_STATIC_MOVES);
  const int num_plays = config_get_num_plays(oracle.config);
  oracle.sim_moves = move_list_create(num_plays);
  oracle.nested_moves = move_list_create(num_plays);
  oracle.sim_results = sim_results_create(0);
  oracle.nested_results = sim_results_create(0);
  oracle.endgame_results = endgame_results_create();
  oracle.endgame_tt = transposition_table_create(0.002);
  oracle.oracle_plies = sim_oracle_env_int("EQNET_ORACLE_PLIES", 2);
  oracle.end_bag = sim_oracle_env_int("EQNET_END_BAG", 14);
  oracle.endgame_plies = sim_oracle_env_int("EQNET_ENDGAME_PLIES", 2);
  oracle.player_iterations = sim_oracle_env_int("EQNET_PLAYER_ITERATIONS", 0);
  const int min_bag = sim_oracle_env_int("EQNET_MIN_BAG", 1);
  const int max_bag = sim_oracle_env_int("EQNET_MAX_BAG", 1000);
  const bool with_static = sim_oracle_env_int("EQNET_ORACLE_STATIC", 1) != 0;
  const bool rollout_net = sim_oracle_env_int("EQNET_ROLLOUT_NET", 0) != 0;
  const int net_iterations = sim_oracle_env_int("EQNET_NET_ITERATIONS", 0);
  PlayersData *players_data = config_get_players_data(oracle.config);
  for (int player_index = 0; player_index < 2; player_index++) {
    oracle.own_tables[player_index] = (PegAdjust *)players_data_get_data(
        players_data, PLAYERS_DATA_TYPE_PEG_ADJUST, player_index);
  }
  oracle.table = peg_adjust_create(config_get_data_paths(oracle.config),
                                   table_name, oracle.errors);
  if (!error_stack_is_empty(oracle.errors)) {
    error_stack_print_and_reset(oracle.errors);
    log_fatal("simoracle: cannot load the table %s", table_name);
  }
  oracle.eqnet = eqnet_create(weights_path, oracle.errors);
  if (!error_stack_is_empty(oracle.errors)) {
    error_stack_print_and_reset(oracle.errors);
    log_fatal("simoracle: cannot load the net %s", weights_path);
  }
  FILE *out = fopen(out_path, "w");
  if (out == NULL) {
    log_fatal("simoracle: cannot open %s", out_path);
  }
  Game *game = oracle.game;
  const LetterDistribution *ld = game_get_ld(game);
  double *values = malloc_or_die(sizeof(double) * (size_t)samples);
  double *wins = malloc_or_die(sizeof(double) * (size_t)samples);
  int position_idx = 0;
  long rollouts = 0;
  for (uint64_t game_idx = 0; position_idx < positions; game_idx++) {
    game_reset(game);
    game_seed(game, seed * UINT64_C(1000003) + game_idx);
    game_set_starting_player_index(game, (int)(game_idx % 2));
    draw_starting_racks(game);
    for (int turn = 0; !game_over(game) && turn < SIM_ORACLE_MAX_TURNS &&
                       position_idx < positions;
         turn++) {
      const int bag_tiles = bag_get_letters(game_get_bag(game));
      if (bag_tiles == 0) {
        // Nothing left to sample in this game.
        break;
      }
      const int mover = game_get_player_on_turn_index(game);
      const uint64_t turn_seed =
          (seed * UINT64_C(7919) + game_idx) * UINT64_C(1009) + (uint64_t)turn;
      if ((turn + (int)game_idx) % stride != 0 || bag_tiles < min_bag ||
          bag_tiles > max_bag) {
        play_move(sim_oracle_sim_move(&oracle, game, SIM_ORACLE_SIM_GAME,
                                      turn_seed),
                  game, NULL);
        continue;
      }
      Move moves[SIM_ORACLE_MAX_MOVES];
      int count = 0;
      char names[SIM_ORACLE_MAX_MOVES][SIM_ORACLE_NAME_LENGTH];
      int picks[SIM_ORACLE_MAX_MOVES];
      int num_picks = 0;
      // Static's best moves with its own table: the first is its choice.
      const MoveGenArgs args = {
          .game = game,
          .move_list = oracle.best,
          .move_record_type = MOVE_RECORD_ALL,
          .move_sort_type = MOVE_SORT_EQUITY,
          .override_kwg = NULL,
          .eq_margin_movegen = 0,
          .target_equity = EQUITY_MAX_VALUE,
      };
      generate_moves(&args);
      move_list_sort_moves(oracle.best);
      const int static_count =
          with_static ? move_list_get_count(oracle.best) : 0;
      Equity own_equities[SIM_ORACLE_MAX_MOVES];
      for (int idx = 0; idx < static_count; idx++) {
        own_equities[count] =
            move_get_equity(move_list_get_move(oracle.best, idx));
        const int added = sim_oracle_add_move(
            moves, &count, move_list_get_move(oracle.best, idx));
        if (idx == 0) {
          (void)snprintf(names[num_picks], SIM_ORACLE_NAME_LENGTH, "static");
          picks[num_picks++] = added;
        }
      }
      Move sim_choice;
      oracle.sim_kind = 0;
      for (int sim_idx = 0; sim_idx < sim_seeds; sim_idx++) {
        const Move *move = sim_oracle_sim_move(
            &oracle, game, SIM_ORACLE_SIM_PLAYER,
            turn_seed * UINT64_C(17) + (uint64_t)sim_idx);
        if (sim_idx == 0) {
          move_copy(&sim_choice, move);
        }
        (void)snprintf(names[num_picks], SIM_ORACLE_NAME_LENGTH, "sim%d",
                       sim_idx);
        picks[num_picks++] = sim_oracle_add_move(moves, &count, move);
      }
      // With the other table.
      sim_oracle_set_table(&oracle, game, oracle.table);
      if (with_static) {
        (void)snprintf(names[num_picks], SIM_ORACLE_NAME_LENGTH, "static_t");
        picks[num_picks++] = sim_oracle_add_move(
            moves, &count, get_top_equity_move(game, oracle.best));
        Player *mover_player = game_get_player(game, mover);
        player_set_eqnet(mover_player, oracle.eqnet, int_to_equity(3), 100);
        (void)snprintf(names[num_picks], SIM_ORACLE_NAME_LENGTH, "static_tn");
        picks[num_picks++] = sim_oracle_add_move(
            moves, &count,
            get_top_move_for_player_on_turn(game, oracle.best, false));
        player_set_eqnet(mover_player, NULL, 0, 0);
      }
      oracle.sim_kind = 1;
      for (int sim_idx = 0; sim_idx < sim_seeds; sim_idx++) {
        const Move *move = sim_oracle_sim_move(
            &oracle, game, SIM_ORACLE_SIM_PLAYER,
            turn_seed * UINT64_C(17) + (uint64_t)sim_idx);
        (void)snprintf(names[num_picks], SIM_ORACLE_NAME_LENGTH, "simt%d",
                       sim_idx);
        picks[num_picks++] = sim_oracle_add_move(moves, &count, move);
      }
      if (rollout_net) {
        // The net on both players, so that every rollout ply is reranked.
        for (int player_index = 0; player_index < 2; player_index++) {
          player_set_eqnet(game_get_player(game, player_index), oracle.eqnet,
                           int_to_equity(3), 100);
        }
        oracle.sim_rerank_rollout = true;
        for (int kind = 2; kind < (net_iterations > 0 ? 4 : 3); kind++) {
          oracle.sim_kind = kind;
          oracle.sim_iterations = kind == 3 ? net_iterations : 0;
          for (int sim_idx = 0; sim_idx < sim_seeds; sim_idx++) {
            const Move *move = sim_oracle_sim_move(
                &oracle, game, SIM_ORACLE_SIM_PLAYER,
                turn_seed * UINT64_C(17) + (uint64_t)sim_idx);
            (void)snprintf(names[num_picks], SIM_ORACLE_NAME_LENGTH, "%s%d",
                           kind == 2 ? "simn" : "simf", sim_idx);
            picks[num_picks++] = sim_oracle_add_move(moves, &count, move);
          }
        }
        oracle.sim_rerank_rollout = false;
        oracle.sim_iterations = 0;
        for (int player_index = 0; player_index < 2; player_index++) {
          player_set_eqnet(game_get_player(game, player_index), NULL, 0, 0);
        }
      }
      oracle.sim_kind = 0;
      sim_oracle_set_table(&oracle, game, NULL);
      // The oracle moves: every move chosen, and static's own best three.
      bool chosen[SIM_ORACLE_MAX_MOVES] = {false};
      int distinct = 0;
      for (int pick_idx = 0; pick_idx < num_picks; pick_idx++) {
        if (!chosen[picks[pick_idx]]) {
          chosen[picks[pick_idx]] = true;
          distinct++;
        }
      }
      const bool evaluate = distinct > 1;
      (void)fprintf(out, "P %d %llu %d %d %d %d\n", position_idx,
                    (unsigned long long)game_idx, turn, bag_tiles,
                    sim_oracle_spread(game, mover), evaluate ? count : 1);
      for (int pick_idx = 0; pick_idx < num_picks; pick_idx++) {
        (void)fprintf(out, "K %d %s %d\n", position_idx, names[pick_idx],
                      evaluate ? picks[pick_idx] : 0);
      }
      for (int move_idx = 0; move_idx < (evaluate ? count : 1); move_idx++) {
        const Move *move = evaluate ? &moves[move_idx] : &moves[picks[0]];
        StringBuilder *move_sb = string_builder_create();
        string_builder_add_move(move_sb, game_get_board(game), move, ld, false);
        (void)fprintf(out, "C %d %d %d %.3f %s", position_idx, move_idx,
                      equity_to_int(move_get_score(move)),
                      move_idx < static_count
                          ? (double)own_equities[move_idx] / 1000.0
                          : 0.0,
                      string_builder_peek(move_sb));
        string_builder_destroy(move_sb);
        if (evaluate) {
          (void)fprintf(out, " V");
          for (int sample = 0; sample < samples; sample++) {
            values[sample] = sim_oracle_rollout(
                &oracle, game, move,
                turn_seed * UINT64_C(1000003) + (uint64_t)sample,
                &wins[sample]);
            (void)fprintf(out, " %.3f", values[sample]);
            rollouts++;
          }
          (void)fprintf(out, " W");
          for (int sample = 0; sample < samples; sample++) {
            (void)fprintf(out, " %.4f", wins[sample]);
          }
        }
        (void)fprintf(out, "\n");
      }
      (void)fflush(out);
      position_idx++;
      play_move(&sim_choice, game, NULL);
    }
  }
  (void)fclose(out);
  (void)fprintf(stderr,
                "SIMORACLE positions %d oracle rollouts %ld player sims %ld "
                "iterations %ld\n",
                position_idx, rollouts, oracle.player_sims_run,
                oracle.player_sim_iterations_run);
  for (int kind = 0; kind < SIM_ORACLE_SIM_KINDS; kind++) {
    if (oracle.kind_cpu_seconds[kind] > 0) {
      (void)fprintf(stderr, "SIMORACLE kind %d iterations per CPU-second %.0f\n",
                    kind,
                    (double)oracle.kind_iterations[kind] /
                        oracle.kind_cpu_seconds[kind]);
    }
  }
  free(values);
  free(wins);
  sim_oracle_set_table(&oracle, game, NULL);
  eqnet_destroy(oracle.eqnet);
  peg_adjust_destroy(oracle.table);
  transposition_table_destroy(oracle.endgame_tt);
  endgame_results_destroy(oracle.endgame_results);
  endgame_ctx_destroy(oracle.endgame_ctx);
  sim_ctx_destroy(oracle.sim_ctx);
  sim_ctx_destroy(oracle.nested_ctx);
  sim_results_destroy(oracle.sim_results);
  sim_results_destroy(oracle.nested_results);
  move_list_destroy(oracle.sim_moves);
  move_list_destroy(oracle.nested_moves);
  move_list_destroy(oracle.best);
  game_destroy(oracle.work);
  error_stack_destroy(oracle.errors);
  config_destroy(oracle.config);
}
