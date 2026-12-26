// Measures which plays a sim rules out, and what that costs.
//
// Positions come from static self-play, one per game, a fixed number of each
// kind the pruning rules treat differently (see SimPruneKind): openings and
// later turns with similar plays near the top, racks where moving the blank
// changes the score, won and lost games simmed for win% alone, and the rest.
//
//   ./bin/magpie_test simprunefreq  (how often each case comes up)
//   ./bin/magpie_test simpruneref   (writes simprune_ref.txt)
//   ./bin/magpie_test simprune      (scores decisions against it)
//
// The reference gives each of 15 plays the same 8000 rollouts, with the
// minimum set to the budget, since a sim checks no stop condition before every
// play has its minimum. Regret is the reference value a decision gives up, in
// percentage points of the value the sim ranks by. Class regret is the part of
// it due to choosing the wrong one of several similar plays. A false stop is a
// sim that stopped because its result was certain although the reference says
// the play it chose is not that close to 0% or 100%.
//
// SIMPRUNE_PLAYS is how many plays each position has, up to 100. It must be the
// same for the reference and the runs scored against it.
//
// The positions, candidates and seeds are the same for every build, and each
// decision is printed, so builds can be compared decision by decision.
// SIMPRUNE_SETTINGS runs one set of settings in place of the table's, and
// SIMPRUNE_KIND only the positions of one kind. SIMPRUNE_WIN_PCT_ONLY sims
// every position for win% alone, and not only the won and lost ones.
// SIMPRUNE_SEEDS is how many seeds each position is simmed with, up to 4.
//
// Two more apply to the reference and the runs scored against it alike.
// SIMPRUNE_WITH_SPREAD counts spread in the won and lost games too, and
// SIMPRUNE_LEAD is how far ahead or behind those are at least.

#include "sim_prune_test.h"

#include "../src/compat/memory_info.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/bai_result.h"
#include "../src/ent/board.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/str/move_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  SIMPRUNE_NUM_PLAYS = 15,
  SIMPRUNE_MAX_PLAYS = 100,
  SIMPRUNE_TOP_PLAYS = 5,
  SIMPRUNE_FREQUENCY_PLAYS = 300,
  SIMPRUNE_FREQUENCY_GAMES = 200,
  SIMPRUNE_MOVE_CAPACITY = 100000,
  SIMPRUNE_MAX_GAMES = 20000,
  SIMPRUNE_GAME_SEED = 90001,
  SIMPRUNE_REF_ITERS_PER_PLAY = 8000,
  SIMPRUNE_REF_SEED = 1000003,
  SIMPRUNE_MAX_SEEDS = 4,
  SIMPRUNE_MAX_MOVE_STRING = 64,
  SIMPRUNE_MAX_LINE = 1024,
  SIMPRUNE_MAX_POSITIONS = 128,
  // A bag this full keeps the position out of the endgame solver's reach.
  SIMPRUNE_MIN_BAG = 8,
  // A lead or deficit of this many points with at most this many tiles in the
  // bag is a game nearly won or lost.
  SIMPRUNE_DECIDED_SPREAD = 60,
  SIMPRUNE_DECIDED_MAX_BAG = 30,
};

static const char *const SIMPRUNE_FILE = "simprune_ref.txt";
static const double SIMPRUNE_Z95 = 1.96;
// A certain result (see the top of the file) further than this from 0% or
// 100% in the reference is a false stop.
static const double SIMPRUNE_FALSE_STOP_MARGIN = 0.01;

typedef enum {
  SIMPRUNE_KIND_REPORTED,
  SIMPRUNE_KIND_OPENING,
  SIMPRUNE_KIND_SIMILAR,
  SIMPRUNE_KIND_BLANK,
  SIMPRUNE_KIND_AHEAD,
  SIMPRUNE_KIND_BEHIND,
  SIMPRUNE_KIND_GENERAL,
  NUMBER_OF_SIMPRUNE_KINDS,
} sim_prune_kind_t;

static const char *const simprune_kind_names[NUMBER_OF_SIMPRUNE_KINDS] = {
    "reported", "opening", "similar", "blank", "ahead", "behind", "general",
};

// How many positions of each kind self-play supplies.
static const int simprune_kind_counts[NUMBER_OF_SIMPRUNE_KINDS] = {
    0, 8, 16, 16, 12, 8, 16,
};

// The positions users reported: similar plays on an opening, and WEeP, which
// WeEP beats whatever happens next.
static const char *const simprune_reported[] = {
    "15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 AGGJRUW/ 0/0 0",
    "3M3URIC4/VElARIUM1Z2L2/1N1R4JA2OY1/1D1K4OR2OO1/TUQUE3B1O1NO1/"
    "1R1P6V1IFF/1E4WHOLE1E1A/AS5EXINES1D/B9I4/E9N4/I2SELADANG4/GAITT10/H14/"
    "15/15 EIPRTW?/ 0/0 0",
};

typedef struct SimPruneVariant {
  const char *name;
  const char *settings;
} SimPruneVariant;

// The sims compared, each against the first.
static const SimPruneVariant simprune_variants[] = {
    {"budget-min10", "-iterations 1500 -minplayiterations 10"},
    {"stop-min500", "-iterations 30000 -minplayiterations 500"},
    {"stop-min50", "-iterations 30000 -minplayiterations 50"},
    {"stop-min1", "-iterations 30000 -minplayiterations 1"},
};

enum {
  NUMBER_OF_SIMPRUNE_VARIANTS =
      sizeof(simprune_variants) / sizeof(simprune_variants[0]),
};

typedef struct SimPrunePlay {
  char move[SIMPRUNE_MAX_MOVE_STRING];
  double win_pct;
  double equity;
  // The value the sims rank by, and its standard error in the reference.
  double utility;
  double utility_se;
} SimPrunePlay;

typedef struct SimPrunePosition {
  sim_prune_kind_t kind;
  char cgp[SIMPRUNE_MAX_LINE];
  SimPrunePlay plays[SIMPRUNE_MAX_PLAYS];
  int num_plays;
} SimPrunePosition;

// Whether two placements put the same letters on the same squares with the
// same tiles, so that they differ at most in which tile is the blank.
static bool simprune_same_letters(const Move *move_1, const Move *move_2) {
  if (move_get_type(move_1) != GAME_EVENT_TILE_PLACEMENT_MOVE ||
      move_get_type(move_2) != GAME_EVENT_TILE_PLACEMENT_MOVE ||
      move_get_dir(move_1) != move_get_dir(move_2) ||
      move_get_row_start(move_1) != move_get_row_start(move_2) ||
      move_get_col_start(move_1) != move_get_col_start(move_2) ||
      move_get_tiles_length(move_1) != move_get_tiles_length(move_2)) {
    return false;
  }
  int blank_balance = 0;
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move_1); tile_idx++) {
    const MachineLetter ml_1 = move_get_tile(move_1, tile_idx);
    const MachineLetter ml_2 = move_get_tile(move_2, tile_idx);
    if (get_unblanked_machine_letter(ml_1) !=
        get_unblanked_machine_letter(ml_2)) {
      return false;
    }
    blank_balance += (int)get_is_blanked(ml_1) - (int)get_is_blanked(ml_2);
  }
  return blank_balance == 0;
}

typedef struct SimPrunePairs {
  // Among the first SIMPRUNE_TOP_PLAYS plays.
  bool similar_in_top;
  bool similar_to_best;
  // Among the first SIMPRUNE_NUM_PLAYS plays: pairs that differ only in where
  // the blank is, and whether some such pair scores differently.
  int same_letters;
  bool same_letters_score_differs;
  // Among all the plays.
  int same_letters_all;
} SimPrunePairs;

static SimPrunePairs simprune_find_pairs(const SortedMoveList *plays,
                                         const Rack *rack) {
  SimPrunePairs pairs = {0};
  const int num_plays = plays->count < SIMPRUNE_FREQUENCY_PLAYS
                            ? plays->count
                            : SIMPRUNE_FREQUENCY_PLAYS;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const Move *play = plays->moves[play_idx];
    for (int other_idx = 0; other_idx < play_idx; other_idx++) {
      const Move *other = plays->moves[other_idx];
      if (play_idx < SIMPRUNE_TOP_PLAYS &&
          move_get_type(play) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
          move_get_similarity_key(play, rack) ==
              move_get_similarity_key(other, rack)) {
        pairs.similar_in_top = true;
        pairs.similar_to_best = pairs.similar_to_best || other_idx == 0;
      }
      if (simprune_same_letters(play, other)) {
        pairs.same_letters_all++;
        if (play_idx < SIMPRUNE_NUM_PLAYS) {
          pairs.same_letters++;
          pairs.same_letters_score_differs =
              pairs.same_letters_score_differs ||
              move_get_score(play) != move_get_score(other);
        }
      }
    }
  }
  return pairs;
}

static void simprune_generate(Game *game, MoveList *move_list) {
  const MoveGenArgs args = {
      .game = game,
      .move_list = move_list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_EQUITY,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves_for_game(&args);
}

// How many plays each position has.
static int simprune_get_num_plays(void) {
  const char *given = getenv("SIMPRUNE_PLAYS");
  const int num_plays =
      given != NULL ? (int)strtol(given, NULL, 10) : SIMPRUNE_NUM_PLAYS;
  assert(num_plays > 1 && num_plays <= SIMPRUNE_MAX_PLAYS);
  return num_plays;
}

// How many seeds each position is simmed with.
static int simprune_get_num_seeds(void) {
  const char *given = getenv("SIMPRUNE_SEEDS");
  const int num_seeds =
      given != NULL ? (int)strtol(given, NULL, 10) : SIMPRUNE_MAX_SEEDS;
  assert(num_seeds > 0 && num_seeds <= SIMPRUNE_MAX_SEEDS);
  return num_seeds;
}

// How far ahead or behind the won and lost games are at least.
static int simprune_get_decided_spread(void) {
  const char *given = getenv("SIMPRUNE_LEAD");
  return given != NULL ? (int)strtol(given, NULL, 10) : SIMPRUNE_DECIDED_SPREAD;
}

// Whether the kind is one to measure.
static bool simprune_kind_is_wanted(const sim_prune_kind_t kind) {
  const char *given_kind = getenv("SIMPRUNE_KIND");
  return given_kind == NULL ||
         strings_equal(given_kind, simprune_kind_names[kind]);
}

static Config *simprune_create_config(void) {
  char *settings = get_formatted_string(
      "set -lex CSW24 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays %d -plies 2 -threads %d -tlim 0 -savesettings false "
      "-autosavegcg false",
      simprune_get_num_plays(), get_num_cores());
  Config *config = config_create_or_die(settings);
  free(settings);
  return config;
}

static void simprune_start_game(Game *game, const int game_idx) {
  game_reset(game);
  game_seed(game, SIMPRUNE_GAME_SEED + (uint64_t)game_idx);
  draw_starting_racks(game);
}

void test_sim_prune_frequency(void) {
  Config *config = simprune_create_config();
  Game *game = config_game_create(config);
  MoveList *move_list = move_list_create(SIMPRUNE_MOVE_CAPACITY);
  // Turns without and with a blank on the rack.
  int num_turns[2] = {0};
  int num_similar_in_top[2] = {0};
  int num_similar_to_best[2] = {0};
  int num_same_letters[2] = {0};
  int num_score_differs[2] = {0};
  int64_t sum_same_letters_all[2] = {0};
  for (int game_idx = 0; game_idx < SIMPRUNE_FREQUENCY_GAMES; game_idx++) {
    simprune_start_game(game, game_idx);
    while (game_get_game_end_reason(game) == GAME_END_REASON_NONE &&
           bag_get_letters(game_get_bag(game)) >= SIMPRUNE_MIN_BAG) {
      simprune_generate(game, move_list);
      SortedMoveList *plays = sorted_move_list_create(move_list);
      const Rack *rack = player_get_rack(
          game_get_player(game, game_get_player_on_turn_index(game)));
      const int has_blank =
          rack_get_letter(rack, BLANK_MACHINE_LETTER) > 0 ? 1 : 0;
      const SimPrunePairs pairs = simprune_find_pairs(plays, rack);
      num_turns[has_blank]++;
      num_similar_in_top[has_blank] += pairs.similar_in_top;
      num_similar_to_best[has_blank] += pairs.similar_to_best;
      num_same_letters[has_blank] += pairs.same_letters > 0;
      num_score_differs[has_blank] += pairs.same_letters_score_differs;
      sum_same_letters_all[has_blank] += pairs.same_letters_all;
      play_move(plays->moves[0], game, NULL);
      sorted_move_list_destroy(plays);
    }
  }
  for (int has_blank = 0; has_blank < 2; has_blank++) {
    const double percent = 100.0 / (double)num_turns[has_blank];
    printf("SIMPRUNE freq blank=%d turns=%d similar_in_top%d=%.1f%% "
           "similar_to_best=%.1f%% same_letters_in_top%d=%.1f%% "
           "score_differs=%.1f%% same_letter_pairs_in_top%d=%.2f\n",
           has_blank, num_turns[has_blank], SIMPRUNE_TOP_PLAYS,
           percent * num_similar_in_top[has_blank],
           percent * num_similar_to_best[has_blank], SIMPRUNE_NUM_PLAYS,
           percent * num_same_letters[has_blank],
           percent * num_score_differs[has_blank], SIMPRUNE_FREQUENCY_PLAYS,
           (double)sum_same_letters_all[has_blank] /
               (double)num_turns[has_blank]);
  }
  move_list_destroy(move_list);
  game_destroy(game);
  config_destroy(config);
}

static bool simprune_position_is_kind(const Game *game,
                                      const SortedMoveList *plays,
                                      const sim_prune_kind_t kind) {
  const int on_turn_index = game_get_player_on_turn_index(game);
  const Player *player = game_get_player(game, on_turn_index);
  const Player *opponent = game_get_player(game, 1 - on_turn_index);
  const int spread =
      equity_to_int(player_get_score(player) - player_get_score(opponent));
  const int bag_letters = bag_get_letters(game_get_bag(game));
  const bool is_opening = board_get_tiles_played(game_get_board(game)) == 0;
  const SimPrunePairs pairs =
      simprune_find_pairs(plays, player_get_rack(player));
  switch (kind) {
  case SIMPRUNE_KIND_OPENING:
    return is_opening && pairs.similar_in_top;
  case SIMPRUNE_KIND_SIMILAR:
    return !is_opening && pairs.similar_to_best;
  case SIMPRUNE_KIND_BLANK:
    return pairs.same_letters_score_differs;
  case SIMPRUNE_KIND_AHEAD:
    return spread >= simprune_get_decided_spread() &&
           bag_letters <= SIMPRUNE_DECIDED_MAX_BAG;
  case SIMPRUNE_KIND_BEHIND:
    return spread <= -simprune_get_decided_spread() &&
           bag_letters <= SIMPRUNE_DECIDED_MAX_BAG;
  case SIMPRUNE_KIND_GENERAL:
    return !is_opening;
  case SIMPRUNE_KIND_REPORTED:
  case NUMBER_OF_SIMPRUNE_KINDS:
    break;
  }
  return false;
}

// Plays game_idx's game until a position of the kind, skipping a number of
// turns that varies by game. Returns its CGP, or NULL if there is none.
static char *simprune_find_position(Game *game, MoveList *move_list,
                                    const int game_idx,
                                    const sim_prune_kind_t kind) {
  int turns_to_skip = kind == SIMPRUNE_KIND_OPENING ? 0 : game_idx % 8;
  simprune_start_game(game, game_idx);
  while (game_get_game_end_reason(game) == GAME_END_REASON_NONE &&
         bag_get_letters(game_get_bag(game)) >= SIMPRUNE_MIN_BAG) {
    simprune_generate(game, move_list);
    SortedMoveList *plays = sorted_move_list_create(move_list);
    char *cgp = NULL;
    if (turns_to_skip > 0) {
      turns_to_skip--;
    } else if (simprune_position_is_kind(game, plays, kind)) {
      cgp = game_get_cgp(game, true);
      strip_cgp_opp_rack(cgp);
    }
    if (cgp == NULL) {
      play_move(plays->moves[0], game, NULL);
    }
    sorted_move_list_destroy(plays);
    if (cgp != NULL) {
      return cgp;
    }
  }
  return NULL;
}

// Won and lost games are simmed for win% alone, the case in which a play can
// reach 0% or 100%, unless SIMPRUNE_WITH_SPREAD is set.
static bool simprune_kind_is_win_pct_only(const sim_prune_kind_t kind) {
  return getenv("SIMPRUNE_WITH_SPREAD") == NULL &&
         (kind == SIMPRUNE_KIND_AHEAD || kind == SIMPRUNE_KIND_BEHIND);
}

static const char *simprune_spread_settings(const bool win_pct_only) {
  return win_pct_only ? "-uwin 1 -uspread 0"
                      : "-uwin 1 -uspread 0.5 -uspreadscale 100";
}

// Loads the position, generates the candidates and sims them.
static void simprune_sim(Config *config, const bool win_pct_only,
                         const char *cgp, const char *settings,
                         const int seed) {
  char *set_command = get_formatted_string(
      "set %s %s -seed %d", simprune_spread_settings(win_pct_only), settings,
      seed);
  load_and_exec_config_or_die(config, set_command);
  free(set_command);
  char *cgp_command = get_formatted_string("cgp %s", cgp);
  load_and_exec_config_or_die(config, cgp_command);
  free(cgp_command);
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(config, "sim");
}

static void simprune_move_string(const Config *config, const Move *move,
                                 char *out) {
  StringBuilder *move_string_builder = string_builder_create();
  string_builder_add_move_description(move_string_builder, move,
                                      config_get_ld(config));
  (void)snprintf(out, SIMPRUNE_MAX_MOVE_STRING, "%s",
                 string_builder_peek(move_string_builder));
  string_builder_destroy(move_string_builder);
}

// With no spread weight a sim keeps no utility, which is then the win%.
static double simprune_play_utility(const SimResults *sim_results,
                                    const SimmedPlay *simmed_play,
                                    double *standard_error) {
  const bool has_utility = sim_results_get_utility_w_spread(sim_results) > 0.0;
  *standard_error =
      stat_get_sem(has_utility ? simmed_play_get_utility_stat(simmed_play)
                               : simmed_play_get_win_pct_stat(simmed_play));
  return has_utility ? simmed_play_get_exact_utility_mean(simmed_play)
                     : simmed_play_get_exact_win_pct_mean(simmed_play);
}

static void simprune_write_reference(Config *config, FILE *file,
                                     const int pos_idx,
                                     const sim_prune_kind_t kind,
                                     const char *cgp) {
  char *settings = get_formatted_string(
      "-iterations %d -minplayiterations %d -scond none -sr rr",
      simprune_get_num_plays() * SIMPRUNE_REF_ITERS_PER_PLAY,
      SIMPRUNE_REF_ITERS_PER_PLAY);
  simprune_sim(config, simprune_kind_is_win_pct_only(kind), cgp, settings,
               SIMPRUNE_REF_SEED);
  free(settings);
  fprintf_or_die(file, "P\t%d\t%s\n", (int)kind, cgp);
  const SimResults *sim_results = config_get_sim_results(config);
  const int num_plays = sim_results_get_number_of_plays(sim_results);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    char move[SIMPRUNE_MAX_MOVE_STRING];
    simprune_move_string(config, simmed_play_get_move(simmed_play), move);
    double utility_se = 0.0;
    const double utility =
        simprune_play_utility(sim_results, simmed_play, &utility_se);
    fprintf_or_die(file, "M\t%s\t%.9f\t%.9f\t%.9f\t%.9f\n", move,
                   simmed_play_get_exact_win_pct_mean(simmed_play),
                   simmed_play_get_exact_equity_mean(simmed_play), utility,
                   utility_se);
  }
  printf("SIMPRUNE ref pos=%d kind=%s plays=%d rollouts=%llu\n", pos_idx,
         simprune_kind_names[kind], num_plays,
         (unsigned long long)sim_results_get_iteration_count(sim_results));
  (void)fflush(stdout);
}

void test_sim_prune_reference(void) {
  FILE *file = fopen_or_die(SIMPRUNE_FILE, "w");
  Config *config = simprune_create_config();
  int pos_idx = 0;
  const int num_reported =
      (int)(sizeof(simprune_reported) / sizeof(simprune_reported[0]));
  for (int reported_idx = 0; reported_idx < num_reported &&
                             simprune_kind_is_wanted(SIMPRUNE_KIND_REPORTED);
       reported_idx++) {
    simprune_write_reference(config, file, pos_idx++, SIMPRUNE_KIND_REPORTED,
                             simprune_reported[reported_idx]);
  }
  Game *game = config_game_create(config);
  MoveList *move_list = move_list_create(SIMPRUNE_MOVE_CAPACITY);
  int game_idx = 0;
  for (int kind_idx = 0; kind_idx < NUMBER_OF_SIMPRUNE_KINDS; kind_idx++) {
    const sim_prune_kind_t kind = (sim_prune_kind_t)kind_idx;
    if (!simprune_kind_is_wanted(kind)) {
      continue;
    }
    int num_found = 0;
    while (num_found < simprune_kind_counts[kind_idx]) {
      assert(game_idx < SIMPRUNE_MAX_GAMES);
      char *cgp = simprune_find_position(game, move_list, game_idx++, kind);
      if (cgp == NULL) {
        continue;
      }
      simprune_write_reference(config, file, pos_idx++, kind, cgp);
      free(cgp);
      num_found++;
    }
  }
  move_list_destroy(move_list);
  game_destroy(game);
  config_destroy(config);
  fclose_or_die(file);
}

// Splits line in place at its tabs. Returns the number of fields.
static int simprune_split(char *line, char **fields, const int max_fields) {
  int num_fields = 0;
  char *cursor = line;
  while (cursor != NULL && num_fields < max_fields) {
    fields[num_fields++] = cursor;
    cursor = strchr(cursor, '\t');
    if (cursor != NULL) {
      *cursor = '\0';
      cursor++;
    }
  }
  return num_fields;
}

static int simprune_read_reference(SimPrunePosition *positions) {
  FILE *file = fopen_or_die(SIMPRUNE_FILE, "r");
  char line[SIMPRUNE_MAX_LINE];
  char *fields[6];
  int num_positions = 0;
  while (fgets(line, sizeof(line), file) != NULL) {
    line[strcspn(line, "\n")] = '\0';
    const int num_fields = simprune_split(line, fields, 6);
    if (strings_equal(fields[0], "P")) {
      assert(num_fields == 3 && num_positions < SIMPRUNE_MAX_POSITIONS);
      SimPrunePosition *position = &positions[num_positions++];
      position->kind = (sim_prune_kind_t)strtol(fields[1], NULL, 10);
      position->num_plays = 0;
      (void)snprintf(position->cgp, sizeof(position->cgp), "%s", fields[2]);
      continue;
    }
    assert(num_fields == 6 && num_positions > 0);
    SimPrunePosition *position = &positions[num_positions - 1];
    assert(position->num_plays < SIMPRUNE_MAX_PLAYS);
    SimPrunePlay *play = &position->plays[position->num_plays++];
    (void)snprintf(play->move, sizeof(play->move), "%s", fields[1]);
    play->win_pct = strtod(fields[2], NULL);
    play->equity = strtod(fields[3], NULL);
    play->utility = strtod(fields[4], NULL);
    play->utility_se = strtod(fields[5], NULL);
  }
  fclose_or_die(file);
  return num_positions;
}

static int simprune_find_play(const Config *config,
                              const SimPrunePosition *position,
                              const Move *move) {
  char move_string[SIMPRUNE_MAX_MOVE_STRING];
  simprune_move_string(config, move, move_string);
  for (int play_idx = 0; play_idx < position->num_plays; play_idx++) {
    if (strings_equal(position->plays[play_idx].move, move_string)) {
      return play_idx;
    }
  }
  log_fatal("the reference has no play %s", move_string);
  return -1;
}

typedef struct SimPruneOutcome {
  int num_sims;
  double regret;
  double class_regret;
  double rollouts;
  int num_false_stops;
  int num_best;
} SimPruneOutcome;

static void simprune_decide(Config *config, const SimPruneVariant *variant,
                            const SimPrunePosition *position, const int pos_idx,
                            const int seed, SimPruneOutcome *outcome) {
  const bool win_pct_only = getenv("SIMPRUNE_WIN_PCT_ONLY") != NULL ||
                            simprune_kind_is_win_pct_only(position->kind);
  char *settings =
      get_formatted_string("-scond 99 -sr tt %s", variant->settings);
  simprune_sim(config, win_pct_only, position->cgp, settings, seed);
  free(settings);
  const SimResults *sim_results = config_get_sim_results(config);
  const int chosen_sim_idx = sim_results_get_best_move_index(sim_results);
  const SimPrunePlay *chosen = NULL;
  double chosen_utility = 0.0;
  double best_utility = 0.0;
  double best_class_utility = 0.0;
  for (int play_idx = 0;
       play_idx < sim_results_get_number_of_plays(sim_results); play_idx++) {
    const SimPrunePlay *play = &position->plays[simprune_find_play(
        config, position,
        simmed_play_get_move(
            sim_results_get_simmed_play(sim_results, play_idx)))];
    const double utility = win_pct_only ? play->win_pct : play->utility;
    if (play_idx == chosen_sim_idx) {
      chosen = play;
      chosen_utility = utility;
    }
    if (utility > best_utility) {
      best_utility = utility;
    }
    if (sim_results_plays_are_similar(sim_results, chosen_sim_idx, play_idx) &&
        utility > best_class_utility) {
      best_class_utility = utility;
    }
  }
  assert(chosen != NULL);
  const bool certain =
      bai_result_get_status(sim_results_get_bai_result(sim_results)) ==
      BAI_RESULT_STATUS_WIN_PCT_CUTOFF;
  const bool false_stop = certain &&
                          chosen->win_pct > SIMPRUNE_FALSE_STOP_MARGIN &&
                          chosen->win_pct < 1.0 - SIMPRUNE_FALSE_STOP_MARGIN;
  const int num_seeds = simprune_get_num_seeds();
  const double regret = 100.0 * (best_utility - chosen_utility);
  const double class_regret = 100.0 * (best_class_utility - chosen_utility);
  const double rollouts = (double)sim_results_get_iteration_count(sim_results);
  outcome->regret += regret / num_seeds;
  outcome->class_regret += class_regret / num_seeds;
  outcome->rollouts += rollouts / num_seeds;
  outcome->num_false_stops += false_stop;
  outcome->num_best += regret <= 0.0;
  printf("SIMPRUNE decision variant=%s pos=%d kind=%s seed=%d regret=%.6f "
         "class_regret=%.6f rollouts=%.0f status=%d false_stop=%d move=%s\n",
         variant->name, pos_idx, simprune_kind_names[position->kind], seed,
         regret, class_regret, rollouts,
         (int)bai_result_get_status(sim_results_get_bai_result(sim_results)),
         (int)false_stop, chosen->move);
}

// Accumulates per-position means. The positions, not the decisions, are the
// independent units.
typedef struct SimPruneMoments {
  double sum;
  double sum_squares;
  int count;
} SimPruneMoments;

static void simprune_moments_add(SimPruneMoments *moments, const double value) {
  moments->sum += value;
  moments->sum_squares += value * value;
  moments->count++;
}

static double simprune_moments_mean(const SimPruneMoments *moments) {
  return moments->count > 0 ? moments->sum / moments->count : 0.0;
}

// Half-width of the 95% interval for the mean across positions.
static double simprune_moments_half_width(const SimPruneMoments *moments) {
  if (moments->count < 2) {
    return 0.0;
  }
  const double mean = simprune_moments_mean(moments);
  const double variance =
      (moments->sum_squares - moments->count * mean * mean) /
      (moments->count - 1);
  return SIMPRUNE_Z95 * sqrt(variance > 0.0 ? variance : 0.0) /
         sqrt((double)moments->count);
}

// Summarizes one variant's outcomes at the positions of a kind, or at every
// position when kind is NUMBER_OF_SIMPRUNE_KINDS.
static void simprune_print_summary(const SimPruneVariant *variant,
                                   const SimPrunePosition *positions,
                                   const int num_positions,
                                   const SimPruneOutcome *outcomes,
                                   const sim_prune_kind_t kind) {
  SimPruneMoments regret = {0};
  SimPruneMoments class_regret = {0};
  SimPruneMoments rollouts = {0};
  int num_false_stops = 0;
  int num_best = 0;
  for (int pos_idx = 0; pos_idx < num_positions; pos_idx++) {
    if (kind != NUMBER_OF_SIMPRUNE_KINDS && positions[pos_idx].kind != kind) {
      continue;
    }
    const SimPruneOutcome *outcome = &outcomes[pos_idx];
    if (outcome->num_sims == 0) {
      continue;
    }
    simprune_moments_add(&regret, outcome->regret);
    simprune_moments_add(&class_regret, outcome->class_regret);
    simprune_moments_add(&rollouts, outcome->rollouts);
    num_false_stops += outcome->num_false_stops;
    num_best += outcome->num_best;
  }
  if (regret.count == 0) {
    return;
  }
  const int num_decisions = regret.count * simprune_get_num_seeds();
  printf("SIMPRUNE %-14s %-9s positions=%-3d regret=%.4f+/-%.4f "
         "class_regret=%.4f+/-%.4f rollouts=%-6.0f best=%.0f%% "
         "false_stops=%d/%d\n",
         variant->name,
         kind == NUMBER_OF_SIMPRUNE_KINDS ? "all" : simprune_kind_names[kind],
         regret.count, simprune_moments_mean(&regret),
         simprune_moments_half_width(&regret),
         simprune_moments_mean(&class_regret),
         simprune_moments_half_width(&class_regret),
         simprune_moments_mean(&rollouts), 100.0 * num_best / num_decisions,
         num_false_stops, num_decisions);
}

void test_sim_prune(void) {
  SimPrunePosition *positions =
      malloc_or_die(sizeof(SimPrunePosition) * SIMPRUNE_MAX_POSITIONS);
  const int num_positions = simprune_read_reference(positions);
  SimPruneOutcome *outcomes =
      malloc_or_die(sizeof(SimPruneOutcome) * SIMPRUNE_MAX_POSITIONS);
  Config *config = simprune_create_config();
  // To try one set of settings, or one kind of position, in place of them all.
  const SimPruneVariant given_variant = {"given", getenv("SIMPRUNE_SETTINGS")};
  const bool has_given_variant = given_variant.settings != NULL;
  const int num_variants = has_given_variant ? 1 : NUMBER_OF_SIMPRUNE_VARIANTS;
  for (int variant_idx = 0; variant_idx < num_variants; variant_idx++) {
    const SimPruneVariant *variant =
        has_given_variant ? &given_variant : &simprune_variants[variant_idx];
    for (int pos_idx = 0; pos_idx < num_positions; pos_idx++) {
      outcomes[pos_idx] = (SimPruneOutcome){0};
      if (!simprune_kind_is_wanted(positions[pos_idx].kind)) {
        continue;
      }
      for (int seed = 1; seed <= simprune_get_num_seeds(); seed++) {
        simprune_decide(config, variant, &positions[pos_idx], pos_idx, seed,
                        &outcomes[pos_idx]);
        outcomes[pos_idx].num_sims++;
      }
    }
    for (int kind_idx = 0; kind_idx <= NUMBER_OF_SIMPRUNE_KINDS; kind_idx++) {
      simprune_print_summary(variant, positions, num_positions, outcomes,
                             (sim_prune_kind_t)kind_idx);
    }
    (void)fflush(stdout);
  }
  config_destroy(config);
  free(outcomes);
  free(positions);
}
