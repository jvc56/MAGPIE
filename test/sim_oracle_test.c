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
// EQNET_PLIES (2) sets the plies of every simulation the harness runs.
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
//
// EQNET_RLAMC=1 adds, at each sampled position, RLAMC simulations that are
// written in full with EQNET_DUMP (s lines and the k line) and are not among
// the oracle's picks: rl<k>, a simulation with RLAMC on as "-rlamc true" turns
// it on (the settings with "-rlamc true" and EQNET_RLAMC_SET appended give its
// rlamc_args, lamc_args and finish_endgame), and rlx<k>, the same with the
// rerank net on both players and SimArgs.rerank_prior on (the net's correction
// in the RLAMC searches' static equity; its rollout plies stay static). k is
// 0 to EQNET_RLAMC_SEEDS - 1 (2); each runs EQNET_RLAMC_ITERATIONS iterations
// (required) with the seed turn_seed * 17 + 200 + k, the same for rl<k> and
// rlx<k>. They are kinds 7 (rl) and 8 (rlx) of the summary on stderr, which
// then also gives RLAMC's totals for each and the corrections' totals.
//
// EQNET_REPLAY=<file> replays the games of an earlier run from its output
// (written with EQNET_DUMP=1; the same EQNET_SEED, EQNET_STRIDE,
// EQNET_MIN_BAG, EQNET_MAX_BAG, EQNET_SET, EQNET_TABLE, EQNET_WEIGHTS,
// EQNET_SKIP_OWN and EQNET_NUMPLAYS as that run) to recompute what the rerank
// net read there. The turns that are not sampled are played as in that run.
// At a sampled position no player simulation and no oracle runs: the
// position's lines are read from the file, the moves are generated with the
// table EQNET_TABLE as the simulations generated them, the moves of the e
// lines and of the C lines are found among them by their text, and the move
// the run played (the k line of simt0, or of sim0 without EQNET_SKIP_OWN) is
// played. The replay stops at the end of the file, at a position that is not
// complete, or at the first position whose game, turn, bag or margin is not
// the P line's. Lines written to EQNET_OUT, with the mover given the net as
// for the e lines:
//   h  "inputs" and the number of the net's inputs, "lanes" and the number
//      of lane totals, "pick" and the simulation followed, "weights" and
//      the net's file
//   q  position, bag, mover's margin, tiles on the board, unseen tiles (the
//      bag and the opponent's rack), then the twelve bingo-window totals
//      over the board's lanes before the move (EqRerankPosition.before)
//   x  for each e line, in their order: position, whether the move is one
//      the oracle scored (a C line with values), score, tiles played, static
//      equity (three decimals, as the e line), the net's correction (four
//      decimals, as the e line), the net's inputs in the weights file's
//      order (eqnet_rerank_move_inputs), "|", the move
//   y  the same for a scored move that has no e line
// The summary on stderr counts the e lines whose static equity or correction
// the replay did not reproduce.
//
// EQNET_ARMS=<name>,<name>,... adds, at each sampled position, one player
// simulation per arm: the simt simulation (EQNET_TABLE on both players,
// EQNET_PLAYER_ITERATIONS iterations, which the arms need) with simt0's seed,
// so that it draws what simt0 draws, and with the arm's changes. Each is
// written in full with EQNET_DUMP (s lines and the k line, named <arm>0), and
// its pick is one of the oracle's moves (a K line). The arms:
//   fin      SimArgs.finish_endgame on
//   nofin    SimArgs.finish_endgame off
//   mf       SimArgs.use_margin_forecast on
//   finmf    fin and mf
//   p4       4 rollout plies
//   p4fin    p4 and fin
//   peg      SimArgs.rerank_rollout with the low-bag net EQNET_PEG_WEIGHTS on
//            both players: the best EQNET_PEG_K (12) moves within
//            EQNET_PEG_SLACK (12) points, with 1 to 7 tiles in the bag
//   peg1     peg with SimArgs.rerank_reply_only: the net chooses the reply
//            to the simulated play only
//   pegfin   peg and fin
//   peg1fin  peg1 and fin
//   mid      SimArgs.rerank_rollout with the net EQNET_WEIGHTS, as simn
//   eg0      SimArgs.endgame_rollout greedy: a rollout whose bag empties,
//            after the simulated play or any rollout ply, goes to the end of
//            the game by both players' best static plays, scored by the
//            final spread
//   eg2      the same by a 2-ply endgame solve from where the bag emptied,
//            scored by the solved final spread
//   egk<K><D>  the same by a top-K greedy search from where the bag emptied
//            (SIM_ENDGAME_ROLLOUT_TOPK, src/impl/topk_search.h): each side's
//            K best static moves at each of the first D plies, greedy below,
//            scored by the search's final spread. K and D are one digit each
//            (K from 1 to 9, D from 0 to 8): egk22, egk32, egk24, egk31.
//            egk1<D> plays eg0's rollouts and writes eg0's lines.
// An arm may be given as <name>@<iterations> (eg2@5000): its simulation then
// runs that many iterations in place of EQNET_PLAYER_ITERATIONS.
// EQNET_PEG_SLACK must be 1 or more: the rerank reads a slack of 0 as no
// window. EQNET_MAX_SECONDS=<n> starts no position once the run is n seconds
// old, so that the run ends normally and writes the summary below.
// An arm leaves every other setting as simt has it: finish_endgame is the
// config's ("-sfinish", on unless EQNET_SET turns it off) except in the fin
// and nofin arms. The first line on stderr gives the simt settings. The
// summary on stderr gives, for simt and for each arm: its simulations,
// iterations, CPU-seconds and iterations per CPU-second, how often its pick is
// not simt0's, and what its rollouts did (SimRolloutCounts).
//
// EQNET_REF2=1 adds a second referee, whose continuation is the low-bag
// net's. After each scored move's C line comes
//   R  position, index, then "V" and each playout's spread change for the
//      mover and "W" and each playout's win, as in the C line
// from EQNET_SAMPLES playouts with the C line's seeds: the same redraw of the
// opponent's rack and the same bag order. In them every static ply played
// with 1 to 7 tiles in the bag is the low-bag net's choice for the player on
// turn: EQNET_PEG_WEIGHTS, best EQNET_PEG_K (12) moves within EQNET_PEG_SLACK
// (12) points, chosen as the peg arms' rollouts choose
// (get_top_move_for_player_on_turn with the net on both players of the work
// game and the min-bag override at 0, both for that ply only). Static plies
// with more tiles, nested simulation plies and the endgame solve are referee
// 1's. Referee 2's solves have their own transposition table, so referee 1's
// lines are the same with and without EQNET_REF2. After a position's last R
// line comes
//   N  position, the plies at which the net was asked, those at which it
//      chose another move than static's best, and the playouts with such a
//      ply
// A playout with no such ply plays referee 1's playout. The summary on
// stderr gives the totals, referee 2's CPU-seconds, and how many of those
// playouts still have another value than referee 1's: 0 unless the two
// transposition tables make a solve differ.

#include "sim_oracle_test.h"

#include "../src/def/game_history_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/players_data_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/sim_defs.h"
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
#include "../src/ent/move_undo.h"
#include "../src/ent/peg_adjust.h"
#include "../src/ent/player.h"
#include "../src/ent/players_data.h"
#include "../src/ent/rack.h"
#include "../src/ent/rlamc_args.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/ent/thread_control.h"
#include "../src/ent/transposition_table.h"
#include "../src/ent/win_pct.h"
#include "../src/impl/config.h"
#include "../src/impl/endgame.h"
#include "../src/impl/eqnet_rerank.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/rlamc.h"
#include "../src/impl/simmer.h"
#include "../src/impl/topk_search.h"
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
  // EQNET_ARMS: the most arms of a run, and the tiles in the bag up to which
  // the low-bag net acts.
  SIM_ORACLE_MAX_ARMS = 16,
  SIM_ORACLE_PEG_MAX_BAG = 7,
  // Static's three best, three static players, four simulations a seed and
  // the arms.
  SIM_ORACLE_MAX_MOVES = SIM_ORACLE_STATIC_MOVES + 3 +
                         (4 * SIM_ORACLE_MAX_SIM_SEEDS) + SIM_ORACLE_MAX_ARMS,
  // 0 to 3 the simulations of the picks, 4 to 6 the short ones, then the
  // RLAMC simulations rl and rlx, then the arms.
  SIM_ORACLE_ARM_KIND = 9,
  SIM_ORACLE_SIM_KINDS = SIM_ORACLE_ARM_KIND + SIM_ORACLE_MAX_ARMS,
  SIM_ORACLE_RLAMC_KIND = 7,
  SIM_ORACLE_MAX_RLAMC_SEEDS = 8,
  SIM_ORACLE_MAX_TURNS = 80,
  SIM_ORACLE_TAIL_PLIES = 2,
  SIM_ORACLE_NAME_LENGTH = 16,
  // EQNET_REPLAY: the longest move text, number text and start of a line
  // kept, and the size of the list that holds every move of a position.
  SIM_ORACLE_REPLAY_MOVE_LENGTH = 64,
  SIM_ORACLE_REPLAY_NUMBER_LENGTH = 24,
  SIM_ORACLE_REPLAY_LINE_LENGTH = 512,
  SIM_ORACLE_REPLAY_ALL_MOVES = 100000,
};

// EQNET_ARMS: a variant of the simt simulation (see the top of the file).
typedef enum {
  SIM_ORACLE_ARM_NET_NONE,
  SIM_ORACLE_ARM_NET_PEG,
  SIM_ORACLE_ARM_NET_MID,
} sim_oracle_arm_net_t;

typedef struct SimOracleArm {
  const char *name;
  // 1 turns SimArgs.finish_endgame on, -1 off, and 0 leaves the config's.
  int finish;
  bool margin_forecast;
  // The rollout plies, or 0 for the config's.
  int plies;
  // The net that chooses rollout plies, and whether only the reply.
  sim_oracle_arm_net_t net;
  bool reply_only;
  // SimArgs.endgame_rollout (sim_endgame_rollout_t), its solve's or search's
  // plies, and its search's width (0 for the other kinds).
  int endgame_rollout;
  int endgame_plies;
  int endgame_width;
} SimOracleArm;

// The arms' end-of-game rollout (SimArgs.endgame_rollout) and its plies.
#define SIM_ORACLE_NO_EG SIM_ENDGAME_ROLLOUT_OFF, 0

static const SimOracleArm sim_oracle_arm_table[] = {
    {"fin", 1, false, 0, SIM_ORACLE_ARM_NET_NONE, false, SIM_ORACLE_NO_EG},
    {"nofin", -1, false, 0, SIM_ORACLE_ARM_NET_NONE, false, SIM_ORACLE_NO_EG},
    {"mf", 0, true, 0, SIM_ORACLE_ARM_NET_NONE, false, SIM_ORACLE_NO_EG},
    {"finmf", 1, true, 0, SIM_ORACLE_ARM_NET_NONE, false, SIM_ORACLE_NO_EG},
    {"p4", 0, false, 4, SIM_ORACLE_ARM_NET_NONE, false, SIM_ORACLE_NO_EG},
    {"p4fin", 1, false, 4, SIM_ORACLE_ARM_NET_NONE, false, SIM_ORACLE_NO_EG},
    {"peg", 0, false, 0, SIM_ORACLE_ARM_NET_PEG, false, SIM_ORACLE_NO_EG},
    {"peg1", 0, false, 0, SIM_ORACLE_ARM_NET_PEG, true, SIM_ORACLE_NO_EG},
    {"pegfin", 1, false, 0, SIM_ORACLE_ARM_NET_PEG, false, SIM_ORACLE_NO_EG},
    {"peg1fin", 1, false, 0, SIM_ORACLE_ARM_NET_PEG, true, SIM_ORACLE_NO_EG},
    {"mid", 0, false, 0, SIM_ORACLE_ARM_NET_MID, false, SIM_ORACLE_NO_EG},
    {"eg0", 0, false, 0, SIM_ORACLE_ARM_NET_NONE, false,
     SIM_ENDGAME_ROLLOUT_GREEDY, 0},
    {"eg2", 0, false, 0, SIM_ORACLE_ARM_NET_NONE, false,
     SIM_ENDGAME_ROLLOUT_SOLVE, 2},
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
  // EQNET_RLAMC: whether the next player simulation runs with RLAMC, with
  // the template's RLAMC settings, and whether its RLAMC searches read the
  // net's correction (SimArgs.rerank_prior).
  bool sim_rlamc;
  bool sim_rerank_prior;
  SimArgs rlamc_template;
  double kind_cpu_seconds[SIM_ORACLE_SIM_KINDS];
  long kind_iterations[SIM_ORACLE_SIM_KINDS];
  // What the rollouts of each kind's simulations did, and how many ran.
  SimRolloutCounts kind_counts[SIM_ORACLE_SIM_KINDS];
  long kind_sims[SIM_ORACLE_SIM_KINDS];
  // EQNET_ARMS: the arm the next player simulation runs as, or NULL; and
  // whether the simt settings have been written to stderr.
  const SimOracleArm *sim_arm;
  bool base_settings_shown;
  // EQNET_DUMP: every play of each player simulation is written to dump_out
  // as "s position name iterations equity win move".
  // EQNET_ORACLE_NET: the oracle's static plies are chosen by the net.
  bool oracle_net;
  // EQNET_REF2: the second referee's low-bag net and slack; its own endgame
  // solver, so that referee 1's transposition table holds referee 1's solves
  // only; and, for the position being scored, the plies at which its net was
  // asked and those at which it changed static's move.
  const EqNet *ref2_net;
  Equity ref2_slack;
  EndgameCtx *ref2_endgame_ctx;
  EndgameResults *ref2_endgame_results;
  TranspositionTable *ref2_endgame_tt;
  long ref2_asked;
  long ref2_changed;
  FILE *dump_out;
  bool dump_pick_only;
  int dump_position;
  char dump_name[SIM_ORACLE_NAME_LENGTH];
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

static void sim_oracle_add_counts(SimRolloutCounts *total,
                                  const SimRolloutCounts *counts) {
  total->rollouts += counts->rollouts;
  total->ended += counts->ended;
  total->horizon_empty_bag += counts->horizon_empty_bag;
  total->finishes += counts->finishes;
  total->plies += counts->plies;
  total->finish_plies += counts->finish_plies;
  for (int ply = 0; ply < SIM_ROLLOUT_COUNT_PLIES; ply++) {
    total->ply_played[ply] += counts->ply_played[ply];
    total->ply_net[ply] += counts->ply_net[ply];
    total->ply_net_changed[ply] += counts->ply_net_changed[ply];
  }
  total->eg_rollouts += counts->eg_rollouts;
  total->eg_before_horizon += counts->eg_before_horizon;
  total->eg_greedy_plies += counts->eg_greedy_plies;
  total->eg_solves += counts->eg_solves;
  total->eg_solve_cpu_us += counts->eg_solve_cpu_us;
  total->eg_topk_playouts += counts->eg_topk_playouts;
  total->eg_topk_generations += counts->eg_topk_generations;
}

// EQNET_ARMS: reads an arm named egk<K><D>, of length characters, into arm,
// whose name is kept in name_storage. Returns false for any other name.
static bool sim_oracle_parse_topk_arm(const char *name, size_t length,
                                      SimOracleArm *arm, char *name_storage) {
  if (length != 5 || strncmp(name, "egk", 3) != 0 || name[3] < '1' ||
      name[3] > '9' || name[4] < '0' || name[4] > '0' + TOPK_SEARCH_MAX_DEPTH) {
    return false;
  }
  memcpy(name_storage, name, length);
  name_storage[length] = '\0';
  *arm = (SimOracleArm){.name = name_storage,
                        .finish = 0,
                        .margin_forecast = false,
                        .plies = 0,
                        .net = SIM_ORACLE_ARM_NET_NONE,
                        .reply_only = false,
                        .endgame_rollout = SIM_ENDGAME_ROLLOUT_TOPK,
                        .endgame_plies = name[4] - '0',
                        .endgame_width = name[3] - '0'};
  return true;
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
      sim_type == SIM_ORACLE_SIM_PLAYER &&
      (oracle->player_iterations > 0 || oracle->sim_rlamc);
  if (budgeted) {
    // As play_chooser.c runs its simulation, with work in place of time.
    args.bai_options.sample_limit =
        (uint64_t)(oracle->sim_iterations > 0 ? oracle->sim_iterations
                                               : oracle->player_iterations);
    // As the play chooser, whose sims do not use the census.
    args.use_census_rollout = false;
    args.census_rollout_auto = false;
    args.rerank_rollout = oracle->sim_rerank_rollout;
    args.rerank_prior = oracle->sim_rerank_prior;
    if (oracle->sim_rlamc) {
      // As "-rlamc true" sets them (config_fill_sim_args).
      args.rlamc_args = oracle->rlamc_template.rlamc_args;
      args.lamc_args = oracle->rlamc_template.lamc_args;
      args.finish_endgame = oracle->rlamc_template.finish_endgame;
    }
    args.bai_options.sample_minimum = 30;
    args.bai_options.sampling_rule = BAI_SAMPLING_RULE_TOP_TWO_IDS;
    args.bai_options.threshold = BAI_THRESHOLD_NONE;
    args.bai_options.time_limit_seconds = 0;
    if (!oracle->base_settings_shown && oracle->sim_kind == 1) {
      oracle->base_settings_shown = true;
      (void)fprintf(stderr,
                    "SIMORACLE simt settings: plies %d finish_endgame %d "
                    "use_margin_forecast %d bag_cycle %d rerank_rollout %d "
                    "lamc %d rlamc %d census %d utility win %.2f spread %.2f "
                    "scale %.0f iterations %llu\n",
                    args.num_plies, (int)args.finish_endgame,
                    (int)args.use_margin_forecast, (int)args.bag_cycle,
                    (int)args.rerank_rollout, (int)args.lamc_args.enabled,
                    (int)args.rlamc_args.enabled, (int)args.use_census_rollout,
                    args.utility_w_winpct, args.utility_w_spread,
                    args.utility_spread_scale,
                    (unsigned long long)args.bai_options.sample_limit);
    }
    const SimOracleArm *arm = oracle->sim_arm;
    if (arm != NULL) {
      if (arm->finish != 0) {
        args.finish_endgame = arm->finish > 0;
      }
      if (arm->margin_forecast) {
        args.use_margin_forecast = true;
      }
      if (arm->plies > 0) {
        args.num_plies = arm->plies;
      }
      args.rerank_rollout = arm->net != SIM_ORACLE_ARM_NET_NONE;
      args.rerank_reply_only = arm->reply_only;
      args.endgame_rollout = arm->endgame_rollout;
      if (arm->endgame_plies > 0 ||
          arm->endgame_rollout == SIM_ENDGAME_ROLLOUT_TOPK) {
        args.endgame_rollout_plies = arm->endgame_plies;
      }
      if (arm->endgame_width > 0) {
        args.endgame_rollout_width = arm->endgame_width;
      }
    }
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
    oracle->kind_sims[oracle->sim_kind]++;
    const SimRolloutCounts counts = sim_ctx_get_rollout_counts(oracle->sim_ctx);
    sim_oracle_add_counts(&oracle->kind_counts[oracle->sim_kind], &counts);
  }
  if (sim_type == SIM_ORACLE_SIM_PLAYER && simulated &&
      oracle->dump_out != NULL) {
    const SimResults *results = oracle->sim_results;
    const int number_of_plays =
        oracle->dump_pick_only ? 0 : sim_results_get_number_of_plays(results);
    StringBuilder *pick_sb = string_builder_create();
    string_builder_add_move(pick_sb, game_get_board(game), move,
                            game_get_ld(game), false);
    (void)fprintf(oracle->dump_out, "k %d %s %s\n", oracle->dump_position,
                  oracle->dump_name, string_builder_peek(pick_sb));
    string_builder_destroy(pick_sb);
    if (!oracle->dump_pick_only && strcmp(oracle->dump_name, "simt0") == 0) {
      // "e position static-equity net-correction move" for every play: what
      // an ordering of the candidates by static equity plus the net reads.
      Player *mover_player =
          game_get_player(game, game_get_player_on_turn_index(game));
      const EqNet *previous_net = player_get_eqnet(mover_player);
      const Equity previous_slack = player_get_eqnet_slack(mover_player);
      const int previous_max_bag = player_get_eqnet_max_bag(mover_player);
      player_set_eqnet(mover_player, oracle->eqnet, int_to_equity(3), 100);
      for (int play_idx = 0; play_idx < number_of_plays; play_idx++) {
        const SimmedPlay *play = sim_results_get_simmed_play(results, play_idx);
        const Move *play_move_ptr = simmed_play_get_move(play);
        const double correction = eqnet_rerank_move_correction(
            game, oracle->eqnet, play_move_ptr, gen_get_rerank_undo());
        StringBuilder *move_sb = string_builder_create();
        string_builder_add_move(move_sb, game_get_board(game), play_move_ptr,
                                game_get_ld(game), false);
        (void)fprintf(oracle->dump_out, "e %d %.3f %.4f %s\n",
                      oracle->dump_position,
                      (double)move_get_equity(play_move_ptr) / 1000.0,
                      correction, string_builder_peek(move_sb));
        string_builder_destroy(move_sb);
      }
      player_set_eqnet(mover_player, previous_net, previous_slack,
                       previous_max_bag);
    }
    for (int play_idx = 0; play_idx < number_of_plays; play_idx++) {
      const SimmedPlay *play = sim_results_get_simmed_play(results, play_idx);
      StringBuilder *move_sb = string_builder_create();
      string_builder_add_move(move_sb, game_get_board(game),
                              simmed_play_get_move(play), game_get_ld(game),
                              false);
      (void)fprintf(
          oracle->dump_out, "s %d %s %llu %.5f %.6f %s\n",
          oracle->dump_position, oracle->dump_name,
          (unsigned long long)stat_get_num_samples(
              simmed_play_get_equity_stat(play)),
          stat_get_mean(simmed_play_get_equity_stat(play)),
          stat_get_mean(simmed_play_get_win_pct_stat(play)),
          string_builder_peek(move_sb));
      string_builder_destroy(move_sb);
    }
  }
  return move;
}

// The spread the endgame solver reaches for player_index from game, whose
// bag is empty. ref2: with referee 2's solver and transposition table.
static int sim_oracle_solve_endgame(SimOracle *oracle, const Game *game,
                                    int player_index, uint64_t seed,
                                    bool ref2) {
  EndgameCtx **endgame_ctx =
      ref2 ? &oracle->ref2_endgame_ctx : &oracle->endgame_ctx;
  EndgameResults *endgame_results =
      ref2 ? oracle->ref2_endgame_results : oracle->endgame_results;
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
      ref2 ? oracle->ref2_endgame_tt : oracle->endgame_tt,
      /*max_workers=*/0, /*first_win=*/false,
      /*first_win_fallback_moves=*/0, /*use_initial_window=*/false,
      /*initial_alpha=*/0, /*initial_beta=*/0, /*external_deadline_ns=*/0,
      /*actual_move=*/NULL, &endgame_args);
  endgame_solve_inline(endgame_ctx, &endgame_args, endgame_results);
  thread_control_destroy(thread_control);
  const int solver_spread =
      endgame_results_get_spread(endgame_results, ENDGAME_RESULT_BEST, game);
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

// EQNET_REF2: the low-bag net's move for the player on turn in work, which
// has 1 to SIM_ORACLE_PEG_MAX_BAG tiles in the bag, chosen as the peg arms'
// rollouts choose it: with the net on both players and the min-bag override
// at 0, for this ply only. Counts the ply in the position's totals, and sets
// changed when the net chose another move than static's best.
static const Move *sim_oracle_ref2_move(SimOracle *oracle, Game *work,
                                        bool *changed) {
  const EqNet *previous_nets[2];
  Equity previous_slacks[2];
  int previous_max_bags[2];
  for (int player_index = 0; player_index < 2; player_index++) {
    Player *player = game_get_player(work, player_index);
    previous_nets[player_index] = player_get_eqnet(player);
    previous_slacks[player_index] = player_get_eqnet_slack(player);
    previous_max_bags[player_index] = player_get_eqnet_max_bag(player);
    player_set_eqnet(player, oracle->ref2_net, oracle->ref2_slack,
                     SIM_ORACLE_PEG_MAX_BAG);
  }
  eqnet_rerank_set_min_bag_override(0);
  const bool net_acts = eqnet_rerank_acting_net(work) != NULL;
  const Move *move = get_top_move_for_player_on_turn(work, oracle->best, false);
  eqnet_rerank_set_min_bag_override(-1);
  for (int player_index = 0; player_index < 2; player_index++) {
    player_set_eqnet(game_get_player(work, player_index),
                     previous_nets[player_index], previous_slacks[player_index],
                     previous_max_bags[player_index]);
  }
  if (net_acts) {
    oracle->ref2_asked++;
    // As the simmer counts it: the rerank returns static's best as the
    // list's first move, and any other from its own candidates.
    if (move != move_list_get_move(oracle->best, 0)) {
      oracle->ref2_changed++;
      *changed = true;
    }
  }
  return move;
}

// One oracle rollout of move for the player on turn in root: the mover's
// spread change, with the leave terms where the rollout stops before the end
// of the game. ref2: referee 2's rollout (see the top of the file), which
// sets net_changed when its net changed a ply.
static double sim_oracle_rollout(SimOracle *oracle, const Game *root,
                                 const Move *move, uint64_t seed, bool ref2,
                                 double *win, bool *net_changed) {
  *net_changed = false;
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
          sim_oracle_solve_endgame(oracle, work, mover, seed, ref2);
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
      const int bag_tiles = bag_get_letters(game_get_bag(work));
      if (ref2 && bag_tiles >= 1 && bag_tiles <= SIM_ORACLE_PEG_MAX_BAG) {
        next = sim_oracle_ref2_move(oracle, work, net_changed);
      } else {
        next = oracle->oracle_net
                   ? get_top_move_for_player_on_turn(work, oracle->best, false)
                   : get_top_equity_move(work, oracle->best);
      }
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

// EQNET_REPLAY: a move of the earlier run's position, and where the replay
// found it among the generated moves.
typedef struct SimOracleReplayMove {
  char text[SIM_ORACLE_REPLAY_MOVE_LENGTH];
  // An e line's static equity and net correction, as written.
  char equity[SIM_ORACLE_REPLAY_NUMBER_LENGTH];
  char correction[SIM_ORACLE_REPLAY_NUMBER_LENGTH];
  // Whether a C line has playout values.
  bool has_values;
  const Move *move;
  int matches;
} SimOracleReplayMove;

typedef struct SimOracleReplay {
  FILE *file;
  // The simulation whose pick the earlier run played.
  const char *pick_name;
  // Every move of the position.
  MoveList *moves;
  // The position read last: its P line, the pick, the e lines' moves and
  // the C lines' moves.
  int position;
  uint64_t game;
  int turn;
  int bag;
  int margin;
  int count;
  bool has_pick;
  SimOracleReplayMove pick;
  SimOracleReplayMove *candidates;
  int max_candidates;
  int num_candidates;
  SimOracleReplayMove scored[SIM_ORACLE_MAX_MOVES];
  int num_scored;
  bool diverged;
  // For the summary.
  long positions;
  long candidate_moves;
  long candidates_unmatched;
  long equity_mismatches;
  long correction_mismatches;
  long input_mismatches;
  long ambiguous_moves;
  long scored_moves;
  long scored_unmatched;
  long scored_extra;
} SimOracleReplay;

// Reads the next line of file into line, of which it keeps the first
// size - 1 characters. Returns false at the end of the file and for a last
// line without its newline (one that was still being written).
static bool sim_oracle_replay_line(FILE *file, char *line, size_t size) {
  size_t length = 0;
  int next_char = fgetc(file);
  while (next_char != EOF && next_char != '\n') {
    if (length + 1 < size) {
      line[length++] = (char)next_char;
    }
    next_char = fgetc(file);
  }
  line[length] = '\0';
  return next_char == '\n';
}

// The text of line after its first fields fields, which single spaces
// separate, or NULL if the line has no more.
static const char *sim_oracle_replay_after(const char *line, int fields) {
  const char *cursor = line;
  for (int field_idx = 0; field_idx < fields && cursor != NULL; field_idx++) {
    cursor = strchr(cursor, ' ');
    if (cursor != NULL) {
      cursor++;
    }
  }
  return cursor;
}

// Copies text up to end (to its own end when end is NULL) into destination,
// which holds size characters.
static void sim_oracle_replay_copy(char *destination, size_t size,
                                   const char *text, const char *end) {
  const size_t length = end != NULL ? (size_t)(end - text) : strlen(text);
  if (length + 1 > size) {
    log_fatal("simoracle: replay: text too long in '%s'", text);
  }
  memcpy(destination, text, length);
  destination[length] = '\0';
}

// Reads the earlier run's next position. Returns false when the file has no
// further complete position.
static bool sim_oracle_replay_read(SimOracleReplay *replay) {
  replay->has_pick = false;
  replay->num_candidates = 0;
  replay->num_scored = 0;
  replay->count = -1;
  char line[SIM_ORACLE_REPLAY_LINE_LENGTH];
  while (sim_oracle_replay_line(replay->file, line, sizeof(line))) {
    if (line[0] == 'k') {
      // "k position name move"
      const char *name = sim_oracle_replay_after(line, 2);
      const char *move_text = sim_oracle_replay_after(line, 3);
      if (move_text == NULL) {
        log_fatal("simoracle: replay: cannot read '%s'", line);
      }
      const size_t name_length = strlen(replay->pick_name);
      if (strncmp(name, replay->pick_name, name_length) == 0 &&
          name[name_length] == ' ') {
        sim_oracle_replay_copy(replay->pick.text, sizeof(replay->pick.text),
                               move_text, NULL);
        replay->has_pick = true;
      }
    } else if (line[0] == 'e') {
      // "e position static-equity net-correction move"
      const char *equity = sim_oracle_replay_after(line, 2);
      const char *correction = sim_oracle_replay_after(line, 3);
      const char *move_text = sim_oracle_replay_after(line, 4);
      if (move_text == NULL) {
        log_fatal("simoracle: replay: cannot read '%s'", line);
      }
      if (replay->num_candidates == replay->max_candidates) {
        log_fatal("simoracle: replay: more than %d e lines for a position; "
                  "set EQNET_NUMPLAYS as the run had it",
                  replay->max_candidates);
      }
      SimOracleReplayMove *candidate =
          &replay->candidates[replay->num_candidates++];
      sim_oracle_replay_copy(candidate->equity, sizeof(candidate->equity),
                             equity, correction - 1);
      sim_oracle_replay_copy(candidate->correction,
                             sizeof(candidate->correction), correction,
                             move_text - 1);
      sim_oracle_replay_copy(candidate->text, sizeof(candidate->text),
                             move_text, NULL);
    } else if (line[0] == 'P') {
      // "P position game turn bag margin count"
      const char *cursor = line + 1;
      long long fields[6];
      for (int field_idx = 0; field_idx < 6; field_idx++) {
        char *end = NULL;
        fields[field_idx] = strtoll(cursor, &end, 10);
        if (end == cursor) {
          log_fatal("simoracle: replay: cannot read '%s'", line);
        }
        cursor = end;
      }
      replay->position = (int)fields[0];
      replay->game = (uint64_t)fields[1];
      replay->turn = (int)fields[2];
      replay->bag = (int)fields[3];
      replay->margin = (int)fields[4];
      replay->count = (int)fields[5];
      if (replay->count < 1 || replay->count > SIM_ORACLE_MAX_MOVES) {
        log_fatal("simoracle: replay: cannot read '%s'", line);
      }
    } else if (line[0] == 'C') {
      // "C position index score static-equity move", then " V values W
      // wins" for a scored move. No move's text has a field "V".
      const char *move_text = sim_oracle_replay_after(line, 5);
      if (move_text == NULL || replay->count < 0) {
        log_fatal("simoracle: replay: cannot read '%s'", line);
      }
      const char *values = strstr(move_text, " V");
      while (values != NULL && values[2] != ' ' && values[2] != '\0') {
        values = strstr(values + 1, " V");
      }
      SimOracleReplayMove *scored = &replay->scored[replay->num_scored++];
      sim_oracle_replay_copy(scored->text, sizeof(scored->text), move_text,
                             values);
      scored->has_values = values != NULL;
      if (replay->num_scored == replay->count) {
        return true;
      }
    }
    // The s and K lines are not needed.
  }
  return false;
}

static void sim_oracle_replay_match(SimOracleReplayMove *wanted,
                                    const char *text, const Move *move) {
  if (strcmp(wanted->text, text) != 0) {
    return;
  }
  if (wanted->matches == 0) {
    wanted->move = move;
  }
  wanted->matches++;
}

// Writes the x or y line of wanted, a move the replay found. An x line is
// compared with the e line it is for.
static void sim_oracle_replay_write_move(const SimOracle *oracle,
                                         SimOracleReplay *replay,
                                         const EqRerankPosition *position,
                                         Game *game, int position_idx,
                                         const SimOracleReplayMove *wanted,
                                         bool for_candidate, bool scored,
                                         FILE *out) {
  const Move *move = wanted->move;
  MoveUndo *undo = gen_get_rerank_undo();
  float inputs[EQNET_RERANK_MAX_INPUTS];
  eqnet_rerank_move_inputs(position, game, move, undo, inputs);
  // The call that wrote the e line.
  const double correction =
      eqnet_rerank_move_correction(game, oracle->eqnet, move, undo);
  if (move_get_type(move) != GAME_EVENT_PASS) {
    // The inputs written are the ones behind that correction.
    float win;
    if ((double)eqnet_rerank_eval_heads(oracle->eqnet, inputs, &win) !=
        correction) {
      replay->input_mismatches++;
    }
  }
  char equity_text[SIM_ORACLE_REPLAY_NUMBER_LENGTH];
  char correction_text[SIM_ORACLE_REPLAY_NUMBER_LENGTH];
  (void)snprintf(equity_text, sizeof(equity_text), "%.3f",
                 (double)move_get_equity(move) / 1000.0);
  (void)snprintf(correction_text, sizeof(correction_text), "%.4f", correction);
  if (for_candidate) {
    replay->candidate_moves++;
    if (strcmp(equity_text, wanted->equity) != 0) {
      replay->equity_mismatches++;
    }
    if (strcmp(correction_text, wanted->correction) != 0) {
      replay->correction_mismatches++;
    }
  }
  (void)fprintf(out, "%s %d %d %d %d %s %s", for_candidate ? "x" : "y",
                position_idx, scored ? 1 : 0,
                equity_to_int(move_get_score(move)),
                move_get_tiles_played(move), equity_text, correction_text);
  const int num_inputs = eqnet_get_num_inputs(oracle->eqnet);
  for (int input_idx = 0; input_idx < num_inputs; input_idx++) {
    // A zero without its sign.
    (void)fprintf(out, " %.9g",
                  inputs[input_idx] == 0 ? 0.0 : (double)inputs[input_idx]);
  }
  (void)fprintf(out, " | %s\n", wanted->text);
}

// EQNET_REPLAY, at a sampled position, in place of the simulations and the
// oracle: reads the position's lines, writes its q, x and y lines and plays
// the move the earlier run played. Returns false when the file has no
// further complete position and when the game is not the earlier run's.
static bool sim_oracle_replay_position(SimOracle *oracle,
                                       SimOracleReplay *replay, Game *game,
                                       int position_idx, uint64_t game_idx,
                                       int turn, FILE *out) {
  if (!sim_oracle_replay_read(replay)) {
    return false;
  }
  const int mover = game_get_player_on_turn_index(game);
  Player *mover_player = game_get_player(game, mover);
  const int bag_tiles = bag_get_letters(game_get_bag(game));
  const int margin = sim_oracle_spread(game, mover);
  if (replay->position != position_idx || replay->game != game_idx ||
      replay->turn != turn || replay->bag != bag_tiles ||
      replay->margin != margin) {
    (void)fprintf(stderr,
                  "SIMORACLE replay diverged: the file has position %d game "
                  "%llu turn %d bag %d margin %d, the replay position %d "
                  "game %llu turn %d bag %d margin %d\n",
                  replay->position, (unsigned long long)replay->game,
                  replay->turn, replay->bag, replay->margin, position_idx,
                  (unsigned long long)game_idx, turn, bag_tiles, margin);
    replay->diverged = true;
    return false;
  }
  // The moves as the earlier run's simulations generated them
  // (get_top_simming_move), with the table. Every move is kept: static's
  // best with its own table need not be among a simulation's candidates.
  sim_oracle_set_table(oracle, game, oracle->table);
  const MoveGenArgs gen_args = {
      .game = game,
      .move_list = replay->moves,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = player_get_move_sort_type(mover_player),
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&gen_args);
  replay->pick.move = NULL;
  replay->pick.matches = 0;
  for (int idx = 0; idx < replay->num_candidates; idx++) {
    replay->candidates[idx].move = NULL;
    replay->candidates[idx].matches = 0;
  }
  for (int idx = 0; idx < replay->num_scored; idx++) {
    replay->scored[idx].move = NULL;
    replay->scored[idx].matches = 0;
  }
  const int num_moves = move_list_get_count(replay->moves);
  StringBuilder *move_sb = string_builder_create();
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *move = move_list_get_move(replay->moves, move_idx);
    string_builder_clear(move_sb);
    string_builder_add_move(move_sb, game_get_board(game), move,
                            game_get_ld(game), false);
    const char *text = string_builder_peek(move_sb);
    sim_oracle_replay_match(&replay->pick, text, move);
    for (int idx = 0; idx < replay->num_candidates; idx++) {
      sim_oracle_replay_match(&replay->candidates[idx], text, move);
    }
    for (int idx = 0; idx < replay->num_scored; idx++) {
      sim_oracle_replay_match(&replay->scored[idx], text, move);
    }
  }
  string_builder_destroy(move_sb);
  // A position with one legal move was not simulated and has no k line.
  const Move *pick_move = replay->pick.move;
  if (!replay->has_pick && num_moves == 1) {
    pick_move = move_list_get_move(replay->moves, 0);
  }
  if (pick_move == NULL) {
    (void)fprintf(stderr,
                  "SIMORACLE replay diverged: position %d (game %llu turn "
                  "%d) has no move '%s' among its %d\n",
                  position_idx, (unsigned long long)game_idx, turn,
                  replay->has_pick ? replay->pick.text : "(no k line)",
                  num_moves);
    replay->diverged = true;
    sim_oracle_set_table(oracle, game, NULL);
    return false;
  }
  // The mover has the net as for the e lines.
  const EqNet *previous_net = player_get_eqnet(mover_player);
  const Equity previous_slack = player_get_eqnet_slack(mover_player);
  const int previous_max_bag = player_get_eqnet_max_bag(mover_player);
  player_set_eqnet(mover_player, oracle->eqnet, int_to_equity(3), 100);
  // What eqnet_rerank_move_correction loads for the position.
  EqRerankPosition position;
  eqnet_rerank_correction_load(&position, game, oracle->eqnet);
  (void)fprintf(out, "q %d %d %d %d %d", position_idx, position.bag_tiles,
                margin, position.board_tiles, position.unseen_total);
  for (int idx = 0; idx < EQNET_RERANK_LANE_FEATURES; idx++) {
    (void)fprintf(out, " %.9g", position.before[idx]);
  }
  (void)fprintf(out, "\n");
  replay->positions++;
  for (int idx = 0; idx < replay->num_candidates; idx++) {
    const SimOracleReplayMove *candidate = &replay->candidates[idx];
    if (candidate->move == NULL) {
      replay->candidates_unmatched++;
      continue;
    }
    if (candidate->matches > 1) {
      replay->ambiguous_moves++;
    }
    bool scored = false;
    for (int scored_idx = 0; scored_idx < replay->num_scored; scored_idx++) {
      if (replay->scored[scored_idx].has_values &&
          strcmp(replay->scored[scored_idx].text, candidate->text) == 0) {
        scored = true;
      }
    }
    sim_oracle_replay_write_move(oracle, replay, &position, game, position_idx,
                                 candidate, true, scored, out);
  }
  for (int idx = 0; idx < replay->num_scored; idx++) {
    const SimOracleReplayMove *scored = &replay->scored[idx];
    if (!scored->has_values) {
      continue;
    }
    replay->scored_moves++;
    if (scored->move == NULL) {
      replay->scored_unmatched++;
      continue;
    }
    bool is_candidate = false;
    for (int candidate_idx = 0; candidate_idx < replay->num_candidates;
         candidate_idx++) {
      if (strcmp(replay->candidates[candidate_idx].text, scored->text) == 0) {
        is_candidate = true;
      }
    }
    if (!is_candidate) {
      replay->scored_extra++;
      if (scored->matches > 1) {
        replay->ambiguous_moves++;
      }
      sim_oracle_replay_write_move(oracle, replay, &position, game,
                                   position_idx, scored, false, true, out);
    }
  }
  player_set_eqnet(mover_player, previous_net, previous_slack,
                   previous_max_bag);
  sim_oracle_set_table(oracle, game, NULL);
  (void)fflush(out);
  Move pick;
  move_copy(&pick, pick_move);
  play_move(&pick, game, NULL);
  return true;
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
      "-pat auto -threads 1 -plies %d -numplays %d -iterations 1000 "
      "-minplayiterations 30 -scondition none -savesettings false "
      "-autosavegcg false %s",
      sim_oracle_env_int("EQNET_PLIES", 2),
      sim_oracle_env_int("EQNET_NUMPLAYS", 15), extra != NULL ? extra : "");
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
  // Research switches for the frames experiment. EQNET_DUMP=1 writes every
  // play of each player simulation. EQNET_SKIP_OWN=1 leaves out the
  // simulations with the players' own table (the game then follows simt0).
  // EQNET_ORACLE_PAIR=1 has the oracle score a position only when simt0 and
  // simn0 chose different moves.
  const bool dump = sim_oracle_env_int("EQNET_DUMP", 0) != 0;
  const bool skip_own = sim_oracle_env_int("EQNET_SKIP_OWN", 0) != 0;
  const bool oracle_pair = sim_oracle_env_int("EQNET_ORACLE_PAIR", 0) != 0;
  // EQNET_SHORT_ITERATIONS, when above 0, adds simulations whose picks alone
  // are written (k lines), EQNET_SHORT_SEEDS of each: sims<k> with static
  // rollouts at that many iterations, simr<k> the same at
  // EQNET_SHORT_REDUCED iterations, and simq<k> with the net choosing the
  // rollout plies at EQNET_SHORT_REDUCED iterations.
  const int short_iterations = sim_oracle_env_int("EQNET_SHORT_ITERATIONS", 0);
  const int short_reduced = sim_oracle_env_int("EQNET_SHORT_REDUCED", 0);
  const int short_seeds = sim_oracle_env_int("EQNET_SHORT_SEEDS", 4);
  // EQNET_RLAMC: see the top of the file.
  const bool with_rlamc = sim_oracle_env_int("EQNET_RLAMC", 0) != 0;
  const int rlamc_seeds = sim_oracle_env_int("EQNET_RLAMC_SEEDS", 2);
  const int rlamc_iterations = sim_oracle_env_int("EQNET_RLAMC_ITERATIONS", 0);
  RlamcTotals rlamc_kind_totals[2] = {{0}, {0}};
  int rlamc_pairs = 0;
  int rlamc_pairs_differing = 0;
  if (with_rlamc) {
    if (rlamc_iterations <= 0) {
      log_fatal("simoracle: EQNET_RLAMC needs EQNET_RLAMC_ITERATIONS");
    }
    if (rlamc_seeds < 1 || rlamc_seeds > SIM_ORACLE_MAX_RLAMC_SEEDS) {
      log_fatal("simoracle: EQNET_RLAMC_SEEDS must be from 1 to %d",
                SIM_ORACLE_MAX_RLAMC_SEEDS);
    }
    // The RLAMC settings of a sim with "-rlamc true": a config with the same
    // settings and that, read once.
    const char *rlamc_extra = getenv("EQNET_RLAMC_SET");
    char *rlamc_settings = get_formatted_string(
        "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
        "-pat auto -threads 1 -plies %d -numplays 15 -iterations 1000 "
        "-minplayiterations 30 -scondition none -savesettings false "
        "-autosavegcg false %s -rlamc true %s",
        sim_oracle_env_int("EQNET_PLIES", 2), extra != NULL ? extra : "",
        rlamc_extra != NULL ? rlamc_extra : "");
    Config *rlamc_config = config_create_or_die(rlamc_settings);
    free(rlamc_settings);
    config_fill_sim_args(rlamc_config, NULL, NULL, NULL, NULL,
                         &oracle.rlamc_template);
    config_destroy(rlamc_config);
    if (!oracle.rlamc_template.rlamc_args.enabled) {
      log_fatal("simoracle: the RLAMC settings leave RLAMC off");
    }
    const RlamcSettings *level = &oracle.rlamc_template.rlamc_args.levels[0];
    (void)fprintf(stderr,
                  "SIMORACLE rlamc template: depth %d plies 0-%d samples %d "
                  "horizon %d pool %d rounds %d lamc_search %d cache %d peg %d "
                  "skip_finish %d; finish_endgame %d; lamc enabled %d\n",
                  oracle.rlamc_template.rlamc_args.depth, level->last_ply,
                  level->num_samples, level->horizon_plies, level->pool_size,
                  level->rounds, (int)level->lamc_search,
                  (int)level->decision_cache, (int)level->pre_endgame,
                  (int)level->skip_finish,
                  (int)oracle.rlamc_template.finish_endgame,
                  (int)oracle.rlamc_template.lamc_args.enabled);
  }
  // EQNET_ARMS: see the top of the file. The egk arms are made from their
  // names.
  const SimOracleArm *arms[SIM_ORACLE_MAX_ARMS];
  SimOracleArm topk_arms[SIM_ORACLE_MAX_ARMS];
  char topk_arm_names[SIM_ORACLE_MAX_ARMS][SIM_ORACLE_NAME_LENGTH];
  // Each arm's iterations: EQNET_PLAYER_ITERATIONS unless <name>@<n>.
  int arm_iterations[SIM_ORACLE_MAX_ARMS] = {0};
  int num_arms = 0;
  bool arms_use_peg = false;
  long arm_positions = 0;
  long arm_picks_differing[SIM_ORACLE_MAX_ARMS] = {0};
  const char *arms_text = getenv("EQNET_ARMS");
  if (arms_text != NULL && arms_text[0] != '\0') {
    if (oracle.player_iterations <= 0) {
      log_fatal("simoracle: EQNET_ARMS needs EQNET_PLAYER_ITERATIONS");
    }
    const int table_size =
        (int)(sizeof(sim_oracle_arm_table) / sizeof(sim_oracle_arm_table[0]));
    const char *cursor = arms_text;
    while (*cursor != '\0') {
      const char *end = strchr(cursor, ',');
      const size_t item_length =
          end != NULL ? (size_t)(end - cursor) : strlen(cursor);
      // <name>@<iterations>: the arm's own iterations.
      const char *at = memchr(cursor, '@', item_length);
      const size_t length = at != NULL ? (size_t)(at - cursor) : item_length;
      int iterations = oracle.player_iterations;
      if (at != NULL) {
        iterations = (int)strtol(at + 1, NULL, 10);
        if (iterations <= 0) {
          log_fatal("simoracle: EQNET_ARMS has an arm with no iterations "
                    "after @: %s",
                    cursor);
        }
      }
      const SimOracleArm *found = NULL;
      for (int arm_idx = 0; arm_idx < table_size; arm_idx++) {
        const char *name = sim_oracle_arm_table[arm_idx].name;
        if (strlen(name) == length && strncmp(name, cursor, length) == 0) {
          found = &sim_oracle_arm_table[arm_idx];
        }
      }
      if (found == NULL && num_arms < SIM_ORACLE_MAX_ARMS &&
          sim_oracle_parse_topk_arm(cursor, length, &topk_arms[num_arms],
                                    topk_arm_names[num_arms])) {
        found = &topk_arms[num_arms];
      }
      if (found == NULL || num_arms == SIM_ORACLE_MAX_ARMS) {
        log_fatal("simoracle: EQNET_ARMS has an unknown arm or more than %d "
                  "arms: %s",
                  SIM_ORACLE_MAX_ARMS, cursor);
      }
      for (int arm_idx = 0; arm_idx < num_arms; arm_idx++) {
        if (strcmp(arms[arm_idx]->name, found->name) == 0) {
          log_fatal("simoracle: EQNET_ARMS names %s twice", found->name);
        }
      }
      arm_iterations[num_arms] = iterations;
      arms[num_arms++] = found;
      arms_use_peg = arms_use_peg || found->net == SIM_ORACLE_ARM_NET_PEG;
      cursor += item_length + (end != NULL ? 1 : 0);
    }
  }
  // EQNET_REF2: see the top of the file.
  const bool ref2 = sim_oracle_env_int("EQNET_REF2", 0) != 0;
  const int peg_slack = sim_oracle_env_int("EQNET_PEG_SLACK", 12);
  const int peg_top_k = sim_oracle_env_int("EQNET_PEG_K", 12);
  EqNet *peg_net = NULL;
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
  if (arms_use_peg || ref2) {
    const char *peg_weights_path = getenv("EQNET_PEG_WEIGHTS");
    if (peg_weights_path == NULL || peg_weights_path[0] == '\0') {
      log_fatal("simoracle: the peg arms and EQNET_REF2 need "
                "EQNET_PEG_WEIGHTS");
    }
    peg_net = eqnet_create(peg_weights_path, oracle.errors);
    if (!error_stack_is_empty(oracle.errors)) {
      error_stack_print_and_reset(oracle.errors);
      log_fatal("simoracle: cannot load the net %s", peg_weights_path);
    }
    if (peg_top_k < 2 || !eqnet_is_rerank_net(peg_net)) {
      log_fatal("simoracle: EQNET_PEG_K must be 2 or more and "
                "EQNET_PEG_WEIGHTS a rerank net");
    }
    // A slack of 0 is no window at all to the rerank (eqnet_rerank_top_move):
    // the best EQNET_PEG_K moves however far below the best.
    if (peg_slack < 1) {
      log_fatal("simoracle: EQNET_PEG_SLACK must be 1 or more; 0 would "
                "rerank the best %d moves whatever their equity",
                peg_top_k);
    }
    // The net's own number of moves, whatever MAGPIE_RERANK_K says.
    eqnet_set_rerank_top_k(peg_net, peg_top_k);
  }
  if (num_arms > 0) {
    (void)fprintf(stderr,
                  "SIMORACLE arms %s: mid net %s best %d within 3; low-bag "
                  "net %s best %d within %d at 1 to %d tiles\n",
                  arms_text, weights_path, eqnet_get_rerank_top_k(oracle.eqnet),
                  peg_net != NULL ? eqnet_get_path(peg_net) : "none",
                  peg_net != NULL ? eqnet_get_rerank_top_k(peg_net) : 0,
                  peg_slack, (int)SIM_ORACLE_PEG_MAX_BAG);
  }
  if (ref2) {
    oracle.ref2_net = peg_net;
    oracle.ref2_slack = int_to_equity(peg_slack);
    oracle.ref2_endgame_results = endgame_results_create();
    // The size of referee 1's.
    oracle.ref2_endgame_tt = transposition_table_create(0.002);
    (void)fprintf(stderr,
                  "SIMORACLE referee 2: static plies at 1 to %d tiles by the "
                  "low-bag net %s, best %d within %d, for both players\n",
                  (int)SIM_ORACLE_PEG_MAX_BAG, eqnet_get_path(peg_net),
                  eqnet_get_rerank_top_k(peg_net), peg_slack);
  }
  FILE *out = fopen(out_path, "w");
  if (out == NULL) {
    log_fatal("simoracle: cannot open %s", out_path);
  }
  if (dump) {
    oracle.dump_out = out;
  }
  // EQNET_REPLAY: see the top of the file.
  const char *replay_path = getenv("EQNET_REPLAY");
  SimOracleReplay replay = {0};
  if (replay_path != NULL && replay_path[0] != '\0') {
    replay.file = fopen(replay_path, "r");
    if (replay.file == NULL) {
      log_fatal("simoracle: cannot open %s", replay_path);
    }
    replay.pick_name = skip_own ? "simt0" : "sim0";
    replay.moves = move_list_create(SIM_ORACLE_REPLAY_ALL_MOVES);
    replay.max_candidates = num_plays;
    replay.candidates =
        malloc_or_die(sizeof(SimOracleReplayMove) * (size_t)num_plays);
    (void)fprintf(out, "h inputs %d lanes %d pick %s weights %s\n",
                  eqnet_get_num_inputs(oracle.eqnet),
                  (int)EQNET_RERANK_LANE_FEATURES, replay.pick_name,
                  weights_path);
  }
  Game *game = oracle.game;
  const LetterDistribution *ld = game_get_ld(game);
  double *values = malloc_or_die(sizeof(double) * (size_t)samples);
  double *wins = malloc_or_die(sizeof(double) * (size_t)samples);
  // EQNET_REF2: referee 2's values and wins for the move, and its totals.
  double *ref2_values = malloc_or_die(sizeof(double) * (size_t)samples);
  double *ref2_wins = malloc_or_die(sizeof(double) * (size_t)samples);
  double ref2_cpu_seconds = 0;
  long ref2_positions = 0;
  long ref2_moves = 0;
  long ref2_playouts = 0;
  long ref2_playouts_changed = 0;
  long ref2_unchanged_differing = 0;
  long ref2_asked = 0;
  long ref2_changed = 0;
  int position_idx = 0;
  long rollouts = 0;
  double referee_cpu_seconds = 0;
  long referee_moves = 0;
  bool replay_ended = false;
  // EQNET_MAX_SECONDS: no position is started once the run is this old, so
  // that a run of a set length ends normally and writes its summary.
  const int max_seconds = sim_oracle_env_int("EQNET_MAX_SECONDS", 0);
  const time_t run_started = time(NULL);
  bool time_up = false;
  for (uint64_t game_idx = 0;
       position_idx < positions && !replay_ended && !time_up; game_idx++) {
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
      if (max_seconds > 0 &&
          difftime(time(NULL), run_started) >= (double)max_seconds) {
        time_up = true;
        break;
      }
      if (replay.file != NULL) {
        if (!sim_oracle_replay_position(&oracle, &replay, game, position_idx,
                                        game_idx, turn, out)) {
          replay_ended = true;
          break;
        }
        position_idx++;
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
      oracle.dump_position = position_idx;
      int pair_picks[2] = {-1, -2};
      int static_pair_picks[2] = {-1, -2};
      for (int sim_idx = 0; sim_idx < (skip_own ? 0 : sim_seeds); sim_idx++) {
        (void)snprintf(oracle.dump_name, SIM_ORACLE_NAME_LENGTH, "sim%d",
                       sim_idx);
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
        picks[num_picks] = sim_oracle_add_move(
            moves, &count, get_top_equity_move(game, oracle.best));
        static_pair_picks[0] = picks[num_picks];
        num_picks++;
        Player *mover_player = game_get_player(game, mover);
        // EQNET_SLACK: the points below static's best within which the net
        // reranks for static_tn (3 when unset).
        player_set_eqnet(mover_player, oracle.eqnet,
                         int_to_equity(sim_oracle_env_int("EQNET_SLACK", 3)),
                         100);
        (void)snprintf(names[num_picks], SIM_ORACLE_NAME_LENGTH, "static_tn");
        picks[num_picks] = sim_oracle_add_move(
            moves, &count,
            get_top_move_for_player_on_turn(game, oracle.best, false));
        static_pair_picks[1] = picks[num_picks];
        num_picks++;
        player_set_eqnet(mover_player, NULL, 0, 0);
      }
      oracle.sim_kind = 1;
      for (int sim_idx = 0; sim_idx < sim_seeds; sim_idx++) {
        (void)snprintf(oracle.dump_name, SIM_ORACLE_NAME_LENGTH, "simt%d",
                       sim_idx);
        const Move *move = sim_oracle_sim_move(
            &oracle, game, SIM_ORACLE_SIM_PLAYER,
            turn_seed * UINT64_C(17) + (uint64_t)sim_idx);
        if (skip_own && sim_idx == 0) {
          move_copy(&sim_choice, move);
        }
        (void)snprintf(names[num_picks], SIM_ORACLE_NAME_LENGTH, "simt%d",
                       sim_idx);
        picks[num_picks] = sim_oracle_add_move(moves, &count, move);
        if (sim_idx == 0) {
          pair_picks[0] = picks[num_picks];
        }
        num_picks++;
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
            (void)snprintf(oracle.dump_name, SIM_ORACLE_NAME_LENGTH, "%s%d",
                           kind == 2 ? "simn" : "simf", sim_idx);
            const Move *move = sim_oracle_sim_move(
                &oracle, game, SIM_ORACLE_SIM_PLAYER,
                turn_seed * UINT64_C(17) + (uint64_t)sim_idx);
            (void)snprintf(names[num_picks], SIM_ORACLE_NAME_LENGTH, "%s%d",
                           kind == 2 ? "simn" : "simf", sim_idx);
            picks[num_picks] = sim_oracle_add_move(moves, &count, move);
            if (kind == 2 && sim_idx == 0) {
              pair_picks[1] = picks[num_picks];
            }
            num_picks++;
          }
        }
        oracle.sim_rerank_rollout = false;
        oracle.sim_iterations = 0;
        for (int player_index = 0; player_index < 2; player_index++) {
          player_set_eqnet(game_get_player(game, player_index), NULL, 0, 0);
        }
      }
      if (short_iterations > 0 && short_reduced > 0) {
        static const char *const short_names[3] = {"sims", "simr", "simq"};
        oracle.dump_pick_only = true;
        for (int variant = 0; variant < 3; variant++) {
          const bool with_net = variant == 2;
          for (int player_index = 0; player_index < 2; player_index++) {
            player_set_eqnet(game_get_player(game, player_index),
                             with_net ? oracle.eqnet : NULL,
                             with_net ? int_to_equity(3) : 0,
                             with_net ? 100 : 0);
          }
          oracle.sim_rerank_rollout = with_net;
          oracle.sim_kind = 4 + variant;
          oracle.sim_iterations =
              variant == 0 ? short_iterations : short_reduced;
          for (int sim_idx = 0; sim_idx < short_seeds; sim_idx++) {
            (void)snprintf(oracle.dump_name, SIM_ORACLE_NAME_LENGTH, "%s%d",
                           short_names[variant], sim_idx);
            (void)sim_oracle_sim_move(
                &oracle, game, SIM_ORACLE_SIM_PLAYER,
                turn_seed * UINT64_C(17) + UINT64_C(100) + (uint64_t)sim_idx);
          }
        }
        for (int player_index = 0; player_index < 2; player_index++) {
          player_set_eqnet(game_get_player(game, player_index), NULL, 0, 0);
        }
        oracle.dump_pick_only = false;
        oracle.sim_rerank_rollout = false;
        oracle.sim_iterations = 0;
      }
      if (with_rlamc) {
        static const char *const rlamc_names[2] = {"rl", "rlx"};
        oracle.sim_rlamc = true;
        oracle.sim_rerank_rollout = false;
        oracle.sim_iterations = rlamc_iterations;
        for (int sim_idx = 0; sim_idx < rlamc_seeds; sim_idx++) {
          Move rlamc_pick;
          for (int variant = 0; variant < 2; variant++) {
            const bool with_net = variant == 1;
            for (int player_index = 0; player_index < 2; player_index++) {
              player_set_eqnet(game_get_player(game, player_index),
                               with_net ? oracle.eqnet : NULL,
                               with_net ? int_to_equity(3) : 0,
                               with_net ? 100 : 0);
            }
            oracle.sim_rerank_prior = with_net;
            oracle.sim_kind = SIM_ORACLE_RLAMC_KIND + variant;
            (void)snprintf(oracle.dump_name, SIM_ORACLE_NAME_LENGTH, "%s%d",
                           rlamc_names[variant], sim_idx);
            const RlamcTotals before = rlamc_get_totals();
            const Move *move = sim_oracle_sim_move(
                &oracle, game, SIM_ORACLE_SIM_PLAYER,
                turn_seed * UINT64_C(17) + UINT64_C(200) + (uint64_t)sim_idx);
            const RlamcTotals after = rlamc_get_totals();
            RlamcTotals *kind_totals = &rlamc_kind_totals[variant];
            kind_totals->searches += after.searches - before.searches;
            kind_totals->samples += after.samples - before.samples;
            kind_totals->candidates += after.candidates - before.candidates;
            kind_totals->switched += after.switched - before.switched;
            kind_totals->decision_hits +=
                after.decision_hits - before.decision_hits;
            if (variant == 0) {
              move_copy(&rlamc_pick, move);
            } else {
              rlamc_pairs++;
              if (!sim_oracle_same_move(&rlamc_pick, move)) {
                rlamc_pairs_differing++;
              }
            }
          }
        }
        for (int player_index = 0; player_index < 2; player_index++) {
          player_set_eqnet(game_get_player(game, player_index), NULL, 0, 0);
        }
        oracle.sim_rlamc = false;
        oracle.sim_rerank_prior = false;
        oracle.sim_iterations = 0;
      }
      // EQNET_ARMS: the simt simulation of seed 0 again, once for each arm.
      for (int arm_idx = 0; arm_idx < num_arms; arm_idx++) {
        const SimOracleArm *arm = arms[arm_idx];
        if (arm->net != SIM_ORACLE_ARM_NET_NONE) {
          const bool is_peg = arm->net == SIM_ORACLE_ARM_NET_PEG;
          for (int player_index = 0; player_index < 2; player_index++) {
            player_set_eqnet(game_get_player(game, player_index),
                             is_peg ? peg_net : oracle.eqnet,
                             int_to_equity(is_peg ? peg_slack : 3),
                             is_peg ? SIM_ORACLE_PEG_MAX_BAG : 100);
          }
          if (is_peg) {
            // The low-bag net acts from 1 tile in the bag, for this
            // simulation only.
            eqnet_rerank_set_min_bag_override(0);
          }
        }
        oracle.sim_arm = arm;
        oracle.sim_kind = SIM_ORACLE_ARM_KIND + arm_idx;
        oracle.sim_iterations = arm_iterations[arm_idx];
        (void)snprintf(oracle.dump_name, SIM_ORACLE_NAME_LENGTH, "%s0",
                       arm->name);
        const Move *move = sim_oracle_sim_move(
            &oracle, game, SIM_ORACLE_SIM_PLAYER, turn_seed * UINT64_C(17));
        oracle.sim_arm = NULL;
        oracle.sim_iterations = 0;
        if (arm->net != SIM_ORACLE_ARM_NET_NONE) {
          eqnet_rerank_set_min_bag_override(-1);
          for (int player_index = 0; player_index < 2; player_index++) {
            player_set_eqnet(game_get_player(game, player_index), NULL, 0, 0);
          }
        }
        (void)snprintf(names[num_picks], SIM_ORACLE_NAME_LENGTH, "%s0",
                       arm->name);
        picks[num_picks] = sim_oracle_add_move(moves, &count, move);
        if (picks[num_picks] != pair_picks[0]) {
          arm_picks_differing[arm_idx]++;
        }
        num_picks++;
      }
      if (num_arms > 0) {
        arm_positions++;
      }
      oracle.sim_kind = 0;
      sim_oracle_set_table(&oracle, game, NULL);
      // EQNET_ORACLE_TABLE=1: the oracle's rollouts play with EQNET_TABLE, as
      // the player simulations do; otherwise with the players' own table.
      const bool oracle_table = sim_oracle_env_int("EQNET_ORACLE_TABLE", 0) != 0;
      if (oracle_table) {
        sim_oracle_set_table(&oracle, game, oracle.table);
      }
      // The oracle moves: every move chosen, and static's own best three.
      bool chosen[SIM_ORACLE_MAX_MOVES] = {false};
      int distinct = 0;
      for (int pick_idx = 0; pick_idx < num_picks; pick_idx++) {
        if (!chosen[picks[pick_idx]]) {
          chosen[picks[pick_idx]] = true;
          distinct++;
        }
      }
      // EQNET_ORACLE_STATIC_PAIR=1: the oracle scores a position only when
      // static with the table and static with the table and net differ.
      // EQNET_ORACLE_ALWAYS=1: it scores every position with two or more
      // oracle moves.
      const bool evaluate =
          sim_oracle_env_int("EQNET_ORACLE_ALWAYS", 0) != 0
              ? count > 1
              : (sim_oracle_env_int("EQNET_ORACLE_STATIC_PAIR", 0) != 0
                     ? static_pair_picks[0] != static_pair_picks[1]
                     : (oracle_pair ? pair_picks[0] != pair_picks[1]
                                    : distinct > 1));
      if (evaluate && sim_oracle_env_int("EQNET_ORACLE_NET", 0) != 0) {
        // The referee's static plies are the net's, for both players.
        oracle.oracle_net = true;
        for (int player_index = 0; player_index < 2; player_index++) {
          player_set_eqnet(game_get_player(game, player_index), oracle.eqnet,
                           int_to_equity(3), 100);
        }
      }
      (void)fprintf(out, "P %d %llu %d %d %d %d\n", position_idx,
                    (unsigned long long)game_idx, turn, bag_tiles,
                    sim_oracle_spread(game, mover), evaluate ? count : 1);
      for (int pick_idx = 0; pick_idx < num_picks; pick_idx++) {
        (void)fprintf(out, "K %d %s %d\n", position_idx, names[pick_idx],
                      evaluate ? picks[pick_idx] : 0);
      }
      const clock_t referee_started = clock();
      // EQNET_REF2: referee 2's CPU-seconds and changed playouts for the
      // position, kept out of referee 1's figures.
      const bool with_ref2 = ref2 && evaluate;
      double position_ref2_seconds = 0;
      long position_playouts_changed = 0;
      oracle.ref2_asked = 0;
      oracle.ref2_changed = 0;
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
            bool net_changed;
            values[sample] = sim_oracle_rollout(
                &oracle, game, move,
                turn_seed * UINT64_C(1000003) + (uint64_t)sample, false,
                &wins[sample], &net_changed);
            (void)fprintf(out, " %.3f", values[sample]);
            rollouts++;
          }
          (void)fprintf(out, " W");
          for (int sample = 0; sample < samples; sample++) {
            (void)fprintf(out, " %.4f", wins[sample]);
          }
        }
        (void)fprintf(out, "\n");
        if (with_ref2) {
          // The C line's seeds, with referee 2's continuation.
          const clock_t ref2_started = clock();
          (void)fprintf(out, "R %d %d V", position_idx, move_idx);
          for (int sample = 0; sample < samples; sample++) {
            bool net_changed;
            ref2_values[sample] = sim_oracle_rollout(
                &oracle, game, move,
                turn_seed * UINT64_C(1000003) + (uint64_t)sample, true,
                &ref2_wins[sample], &net_changed);
            (void)fprintf(out, " %.3f", ref2_values[sample]);
            ref2_playouts++;
            if (net_changed) {
              position_playouts_changed++;
            } else if (ref2_values[sample] != values[sample] ||
                       ref2_wins[sample] != wins[sample]) {
              // Referee 1's playout, with another value.
              ref2_unchanged_differing++;
            }
          }
          (void)fprintf(out, " W");
          for (int sample = 0; sample < samples; sample++) {
            (void)fprintf(out, " %.4f", ref2_wins[sample]);
          }
          (void)fprintf(out, "\n");
          position_ref2_seconds +=
              (double)(clock() - ref2_started) / (double)CLOCKS_PER_SEC;
        }
      }
      referee_cpu_seconds +=
          (double)(clock() - referee_started) / (double)CLOCKS_PER_SEC -
          position_ref2_seconds;
      referee_moves += evaluate ? count : 0;
      if (with_ref2) {
        (void)fprintf(out, "N %d %ld %ld %ld\n", position_idx,
                      oracle.ref2_asked, oracle.ref2_changed,
                      position_playouts_changed);
        ref2_cpu_seconds += position_ref2_seconds;
        ref2_positions++;
        ref2_moves += count;
        ref2_playouts_changed += position_playouts_changed;
        ref2_asked += oracle.ref2_asked;
        ref2_changed += oracle.ref2_changed;
      }
      if (oracle_table) {
        sim_oracle_set_table(&oracle, game, NULL);
      }
      if (oracle.oracle_net) {
        oracle.oracle_net = false;
        for (int player_index = 0; player_index < 2; player_index++) {
          player_set_eqnet(game_get_player(game, player_index), NULL, 0, 0);
        }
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
  if (replay.file != NULL) {
    (void)fprintf(
        stderr,
        "SIMORACLE replay %s: positions %ld; e-line moves written %ld, static "
        "equity differs %ld, net correction differs %ld, not found %ld; "
        "scored moves %ld, not found %ld, without an e line (y lines) %ld; "
        "moves found more than once %ld; inputs not the correction's %ld\n",
        replay.diverged ? "DIVERGED" : "complete", replay.positions,
        replay.candidate_moves, replay.equity_mismatches,
        replay.correction_mismatches, replay.candidates_unmatched,
        replay.scored_moves, replay.scored_unmatched, replay.scored_extra,
        replay.ambiguous_moves, replay.input_mismatches);
    (void)fclose(replay.file);
    move_list_destroy(replay.moves);
    free(replay.candidates);
  }
  for (int kind = 0; kind < SIM_ORACLE_SIM_KINDS; kind++) {
    if (oracle.kind_cpu_seconds[kind] > 0) {
      (void)fprintf(stderr, "SIMORACLE kind %d iterations per CPU-second %.0f\n",
                    kind,
                    (double)oracle.kind_iterations[kind] /
                        oracle.kind_cpu_seconds[kind]);
    }
  }
  if (num_arms > 0) {
    // simt (kind 1), then each arm.
    for (int row = 0; row <= num_arms; row++) {
      const int kind = row == 0 ? 1 : SIM_ORACLE_ARM_KIND + row - 1;
      const SimRolloutCounts *counts = &oracle.kind_counts[kind];
      const double cpu_seconds = oracle.kind_cpu_seconds[kind];
      const double per_rollout =
          counts->rollouts > 0 ? 100.0 / (double)counts->rollouts : 0.0;
      (void)fprintf(
          stderr,
          "SIMORACLE arm %s: sims %ld at %d iterations, iterations %ld "
          "CPU-seconds %.2f (%.0f iterations per CPU-second); pick not "
          "simt0's %ld of %ld; "
          "rollouts %llu, game over within the plies %llu (%.2f%%), empty "
          "bag at the horizon %llu (%.2f%%), finish ran %llu (%.2f%%), plies "
          "%llu (%.3f a rollout), finish plies %llu (%.2f a finish);",
          row == 0 ? "simt" : arms[row - 1]->name, oracle.kind_sims[kind],
          row == 0 ? oracle.player_iterations : arm_iterations[row - 1],
          oracle.kind_iterations[kind], cpu_seconds,
          cpu_seconds > 0 ? (double)oracle.kind_iterations[kind] / cpu_seconds
                          : 0.0,
          row == 0 ? 0L : arm_picks_differing[row - 1],
          row == 0 ? 0L : arm_positions, (unsigned long long)counts->rollouts,
          (unsigned long long)counts->ended,
          (double)counts->ended * per_rollout,
          (unsigned long long)counts->horizon_empty_bag,
          (double)counts->horizon_empty_bag * per_rollout,
          (unsigned long long)counts->finishes,
          (double)counts->finishes * per_rollout,
          (unsigned long long)counts->plies,
          counts->rollouts > 0
              ? (double)counts->plies / (double)counts->rollouts
              : 0.0,
          (unsigned long long)counts->finish_plies,
          counts->finishes > 0
              ? (double)counts->finish_plies / (double)counts->finishes
              : 0.0);
      for (int ply = 0; ply < SIM_ROLLOUT_COUNT_PLIES; ply++) {
        const uint64_t played = counts->ply_played[ply];
        if (played == 0) {
          continue;
        }
        (void)fprintf(
            stderr,
            " ply %d played %llu net asked %llu (%.2f%%) changed %llu "
            "(%.2f%% of plies, %.2f%% of asked);",
            ply, (unsigned long long)played,
            (unsigned long long)counts->ply_net[ply],
            100.0 * (double)counts->ply_net[ply] / (double)played,
            (unsigned long long)counts->ply_net_changed[ply],
            100.0 * (double)counts->ply_net_changed[ply] / (double)played,
            counts->ply_net[ply] > 0
                ? 100.0 * (double)counts->ply_net_changed[ply] /
                      (double)counts->ply_net[ply]
                : 0.0);
      }
      if (row > 0 &&
          arms[row - 1]->endgame_rollout != SIM_ENDGAME_ROLLOUT_OFF) {
        const double solve_seconds = (double)counts->eg_solve_cpu_us / 1e6;
        (void)fprintf(
            stderr,
            " end-of-game rollouts %llu (%.2f%%), bag emptied before the "
            "horizon %llu (%.2f%%), greedy plies %llu (%.2f a rollout), "
            "solves %llu, solve CPU-seconds %.2f (%.3f ms a solve, %.1f%% of "
            "the arm's);",
            (unsigned long long)counts->eg_rollouts,
            (double)counts->eg_rollouts * per_rollout,
            (unsigned long long)counts->eg_before_horizon,
            (double)counts->eg_before_horizon * per_rollout,
            (unsigned long long)counts->eg_greedy_plies,
            counts->eg_rollouts > 0 ? (double)counts->eg_greedy_plies /
                                          (double)counts->eg_rollouts
                                    : 0.0,
            (unsigned long long)counts->eg_solves, solve_seconds,
            counts->eg_solves > 0
                ? 1000.0 * solve_seconds / (double)counts->eg_solves
                : 0.0,
            cpu_seconds > 0 ? 100.0 * solve_seconds / cpu_seconds : 0.0);
      }
      if (row > 0 &&
          arms[row - 1]->endgame_rollout == SIM_ENDGAME_ROLLOUT_TOPK) {
        // The solves above are the top-K searches, and the greedy plies the
        // moves they played.
        (void)fprintf(
            stderr,
            " top-K searches of width %d and depth %d: playouts %llu (%.2f a "
            "search), generations of a node's best moves %llu (%.2f a "
            "search);",
            arms[row - 1]->endgame_width, arms[row - 1]->endgame_plies,
            (unsigned long long)counts->eg_topk_playouts,
            counts->eg_solves > 0
                ? (double)counts->eg_topk_playouts / (double)counts->eg_solves
                : 0.0,
            (unsigned long long)counts->eg_topk_generations,
            counts->eg_solves > 0 ? (double)counts->eg_topk_generations /
                                        (double)counts->eg_solves
                                  : 0.0);
      }
      (void)fprintf(stderr, "\n");
    }
  }
  {
    double sims_cpu_seconds = 0;
    for (int kind = 0; kind < SIM_ORACLE_SIM_KINDS; kind++) {
      sims_cpu_seconds += oracle.kind_cpu_seconds[kind];
    }
    const double per_position = position_idx > 0 ? 1.0 / position_idx : 0.0;
    (void)fprintf(
        stderr,
        "SIMORACLE CPU-seconds: player sims %.1f (%.2f a position), referee "
        "%.1f (%.2f a position, %ld moves scored), whole process %.1f\n",
        sims_cpu_seconds, sims_cpu_seconds * per_position, referee_cpu_seconds,
        referee_cpu_seconds * per_position, referee_moves,
        (double)clock() / (double)CLOCKS_PER_SEC);
  }
  if (ref2) {
    (void)fprintf(
        stderr,
        "SIMORACLE referee 2: positions %ld, moves scored %ld, playouts %ld; "
        "static plies at 1 to %d tiles: net asked %ld, changed static's move "
        "%ld (%.2f%%); playouts with a changed ply %ld (%.2f%%); playouts with "
        "none whose value is not referee 1's %ld; CPU-seconds %.1f (%.2f a "
        "position scored)\n",
        ref2_positions, ref2_moves, ref2_playouts, (int)SIM_ORACLE_PEG_MAX_BAG,
        ref2_asked, ref2_changed,
        ref2_asked > 0 ? 100.0 * (double)ref2_changed / (double)ref2_asked
                       : 0.0,
        ref2_playouts_changed,
        ref2_playouts > 0
            ? 100.0 * (double)ref2_playouts_changed / (double)ref2_playouts
            : 0.0,
        ref2_unchanged_differing, ref2_cpu_seconds,
        ref2_positions > 0 ? ref2_cpu_seconds / (double)ref2_positions : 0.0);
  }
  if (with_rlamc) {
    static const char *const rlamc_names[2] = {"rl", "rlx"};
    for (int variant = 0; variant < 2; variant++) {
      const int kind = SIM_ORACLE_RLAMC_KIND + variant;
      const RlamcTotals *kind_totals = &rlamc_kind_totals[variant];
      (void)fprintf(
          stderr,
          "SIMORACLE %s iterations %ld CPU-seconds %.2f iterations per "
          "CPU-second %.1f; searches %llu, not static's best %llu, decision "
          "cache hits %llu, recursive rollouts %llu, plays evaluated %llu\n",
          rlamc_names[variant], oracle.kind_iterations[kind],
          oracle.kind_cpu_seconds[kind],
          oracle.kind_cpu_seconds[kind] > 0
              ? (double)oracle.kind_iterations[kind] /
                    oracle.kind_cpu_seconds[kind]
              : 0.0,
          (unsigned long long)kind_totals->searches,
          (unsigned long long)kind_totals->switched,
          (unsigned long long)kind_totals->decision_hits,
          (unsigned long long)kind_totals->samples,
          (unsigned long long)kind_totals->candidates);
    }
    const RlamcPriorTotals prior = rlamc_get_prior_totals();
    (void)fprintf(
        stderr,
        "SIMORACLE rlx prior: searches %llu, corrected %llu, no net on the "
        "player %llu, left static by the bag gate %llu; plays corrected %llu, "
        "mean abs correction %.3f; evaluated plays corrected %llu, mean abs "
        "correction %.3f; best play by corrected equity not static's %llu; "
        "first pool's best plays changed %llu; choice differs from the static "
        "prior's on the same rollouts %llu of %llu\n",
        (unsigned long long)prior.searches,
        (unsigned long long)prior.corrected_searches,
        (unsigned long long)prior.no_net_searches,
        (unsigned long long)prior.gated_searches,
        (unsigned long long)prior.plays,
        prior.plays > 0 ? prior.abs_sum / (double)prior.plays : 0.0,
        (unsigned long long)prior.evaluated_plays,
        prior.evaluated_plays > 0
            ? prior.evaluated_abs_sum / (double)prior.evaluated_plays
            : 0.0,
        (unsigned long long)prior.top_changed,
        (unsigned long long)prior.seeds_changed,
        (unsigned long long)prior.choices_changed,
        (unsigned long long)prior.choices_compared);
    (void)fprintf(stderr, "SIMORACLE rl and rlx picks differ in %d of %d\n",
                  rlamc_pairs_differing, rlamc_pairs);
  }
  free(values);
  free(wins);
  free(ref2_values);
  free(ref2_wins);
  sim_oracle_set_table(&oracle, game, NULL);
  eqnet_destroy(oracle.eqnet);
  eqnet_destroy(peg_net);
  peg_adjust_destroy(oracle.table);
  transposition_table_destroy(oracle.endgame_tt);
  endgame_results_destroy(oracle.endgame_results);
  endgame_ctx_destroy(oracle.endgame_ctx);
  transposition_table_destroy(oracle.ref2_endgame_tt);
  endgame_results_destroy(oracle.ref2_endgame_results);
  endgame_ctx_destroy(oracle.ref2_endgame_ctx);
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
