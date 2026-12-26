#include "belief_sim.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../compat/ctime.h"
#include "../def/belief_defs.h"
#include "../def/board_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../def/inference_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../def/rack_defs.h"
#include "../ent/alias_method.h"
#include "../ent/belief_net.h"
#include "../ent/board.h"
#include "../ent/data_filepaths.h"
#include "../ent/encoded_rack.h"
#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/inference_results.h"
#include "../ent/klv.h"
#include "../ent/leave_rack.h"
#include "../ent/letter_distribution.h"
#include "../ent/move.h"
#include "../ent/observer_net.h"
#include "../ent/player.h"
#include "../ent/rack.h"
#include "../ent/stats.h"
#include "../ent/validated_move.h"
#include "../util/io_util.h"
#include "../util/math_util.h"
#include "../util/string_util.h"
#include "belief_features.h"
#include "belief_inference.h"
#include "gameplay.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
  // A world as the bytes worlds are told apart by: the tiles kept, then the
  // tiles thrown back.
  BELIEF_SIM_WORLD_BYTES = 2 * BELIEF_TILES,
  BELIEF_SIM_MAX_WORLDS =
      BELIEF_SIM_PLACEMENT_WORLDS > BELIEF_SIM_EXCHANGE_WORLDS
          ? BELIEF_SIM_PLACEMENT_WORLDS
          : BELIEF_SIM_EXCHANGE_WORLDS,
};

struct BeliefSim {
  char *lexicon_name;
  BeliefNet *belief_net;
  ObserverNet *observer_net;
  // Whether the networks are another BeliefSim's.
  bool shares_networks;
  // Held for the length of an inference: everything below is its scratch
  // space.
  cpthread_mutex_t mutex;
  BeliefInference *inference;
  // The position the move was made from, and the game the history is played
  // through for the record.
  Game *game_before;
  BeliefRecord record;
  BeliefGuess guess;
  // The tiles kept drawn at random, for the divergence from it.
  BeliefDist uniform_kept;
  uint8_t *kept;
  uint8_t *exchanged;
  uint8_t *worlds;
};

const char *belief_sim_status_get_name(belief_sim_status_t status) {
  switch (status) {
  case BELIEF_SIM_STATUS_USED:
    return "used";
  case BELIEF_SIM_STATUS_NO_HISTORY:
    return "the game's moves are not known";
  case BELIEF_SIM_STATUS_UNSUPPORTED_GAME:
    return "not a classic English game on a 15 by 15 board with racks of 7";
  case BELIEF_SIM_STATUS_NO_OPPONENT_MOVE:
    return "the last event is not a move of the opponent's";
  case BELIEF_SIM_STATUS_PASS:
    return "the move is a pass";
  case BELIEF_SIM_STATUS_PHONY:
    return "the move is a phony taken off";
  case BELIEF_SIM_STATUS_NOT_ASKED:
    return "the inference could not use the networks: the opponent's rack "
           "holds tiles that are not from a phony, or the game's moves are "
           "not known";
  case BELIEF_SIM_STATUS_PHONY_KNOWN:
    return "the move is a phony taken off: its tiles are known and the rest "
           "of the rack a random draw";
  case BELIEF_SIM_STATUS_UNSUPPORTED_HISTORY:
    return "the game does not start from an empty board, or has events "
           "other than moves, phonies taken off, challenge bonuses and time "
           "penalties";
  case BELIEF_SIM_STATUS_KNOWN_TILES:
    return "tiles of the opponent's rack are known and the guess cannot keep "
           "them";
  case BELIEF_SIM_STATUS_BAG:
    return "the bag after the move is not 1 to 86 tiles";
  case BELIEF_SIM_STATUS_NOTHING_TO_GUESS:
    return "the position gives the networks nothing to guess from";
  }
  return "unknown";
}

// Loads one of the lexicon's two network files, by what load does with its
// path. Returns NULL with the reason on the error stack.
static void *belief_sim_load_net(const char *data_paths,
                                 const char *lexicon_name, data_filepath_t type,
                                 void *(*load)(const char *path,
                                               const char **error),
                                 ErrorStack *error_stack) {
  char *filename = data_filepaths_get_readable_filename(
      data_paths, lexicon_name, type, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    free(filename);
    return NULL;
  }
  const char *error = NULL;
  void *net = load(filename, &error);
  if (net == NULL) {
    error_stack_push(
        error_stack, ERROR_STATUS_FILEPATH_FILE_NOT_FOUND,
        get_formatted_string("%s: %s", filename,
                             error == NULL ? "cannot be loaded" : error));
  }
  free(filename);
  // cppcheck-suppress returnDanglingLifetime ; load returns the network, not
  // the address of error that it writes through
  return net;
}

static void *belief_sim_load_belief_net(const char *path, const char **error) {
  return belief_net_load(path, error);
}

static void *belief_sim_load_observer_net(const char *path,
                                          const char **error) {
  return observer_net_load(path, error);
}

static BeliefSim *belief_sim_create_with_networks(const char *lexicon_name,
                                                  BeliefNet *belief_net,
                                                  ObserverNet *observer_net,
                                                  bool shares_networks) {
  BeliefSim *belief_sim = calloc_or_die(1, sizeof(BeliefSim));
  belief_sim->lexicon_name = string_duplicate(lexicon_name);
  belief_sim->shares_networks = shares_networks;
  belief_sim->belief_net = belief_net;
  belief_sim->observer_net = observer_net;
  cpthread_mutex_init(&belief_sim->mutex);
  belief_sim->inference = belief_inference_create(belief_net, observer_net, 1);
  belief_sim->kept =
      malloc_or_die((size_t)BELIEF_SIM_MAX_WORLDS * BELIEF_TILES);
  belief_sim->exchanged =
      malloc_or_die((size_t)BELIEF_SIM_MAX_WORLDS * BELIEF_TILES);
  belief_sim->worlds =
      malloc_or_die((size_t)BELIEF_SIM_MAX_WORLDS * BELIEF_SIM_WORLD_BYTES);
  return belief_sim;
}

BeliefSim *belief_sim_create(const char *data_paths, const char *lexicon_name,
                             ErrorStack *error_stack) {
  if (BOARD_DIM != BELIEF_BOARD_DIM || RACK_SIZE != BELIEF_MAX_KEEP) {
    error_stack_push(
        error_stack, ERROR_STATUS_FILEPATH_FILE_NOT_FOUND,
        get_formatted_string("the belief networks are of a %d by %d board "
                             "and racks of %d, and this build is of a %d by "
                             "%d board and racks of %d",
                             BELIEF_BOARD_DIM, BELIEF_BOARD_DIM,
                             BELIEF_MAX_KEEP, BOARD_DIM, BOARD_DIM, RACK_SIZE));
    return NULL;
  }
  BeliefNet *belief_net = belief_sim_load_net(
      data_paths, lexicon_name, DATA_FILEPATH_TYPE_BELIEF_NET,
      belief_sim_load_belief_net, error_stack);
  if (belief_net == NULL) {
    return NULL;
  }
  ObserverNet *observer_net = belief_sim_load_net(
      data_paths, lexicon_name, DATA_FILEPATH_TYPE_BELIEF_OBSERVER_NET,
      belief_sim_load_observer_net, error_stack);
  if (observer_net == NULL) {
    belief_net_free(belief_net);
    return NULL;
  }
  return belief_sim_create_with_networks(lexicon_name, belief_net, observer_net,
                                         false);
}

BeliefSim *belief_sim_create_sharing_networks(const BeliefSim *belief_sim) {
  return belief_sim_create_with_networks(belief_sim->lexicon_name,
                                         belief_sim->belief_net,
                                         belief_sim->observer_net, true);
}

void belief_sim_destroy(BeliefSim *belief_sim) {
  if (belief_sim == NULL) {
    return;
  }
  belief_inference_destroy(belief_sim->inference);
  game_destroy(belief_sim->game_before);
  if (!belief_sim->shares_networks) {
    belief_net_free(belief_sim->belief_net);
    observer_net_free(belief_sim->observer_net);
  }
  free(belief_sim->kept);
  free(belief_sim->exchanged);
  free(belief_sim->worlds);
  free(belief_sim->lexicon_name);
  free(belief_sim);
}

const char *belief_sim_get_lexicon_name(const BeliefSim *belief_sim) {
  return belief_sim->lexicon_name;
}

// Whether an event only changes scores, which the game's scores then hold:
// it is not a move of the record.
static bool belief_sim_event_is_score_only(game_event_t event_type) {
  return event_type == GAME_EVENT_CHALLENGE_BONUS ||
         event_type == GAME_EVENT_TIME_PENALTY;
}

// Whether the event at event_index, of the num_played_events played, is a
// tile placement whose tiles were returned as a phony.
static bool belief_sim_event_is_challenged_off(const GameHistory *game_history,
                                               int event_index,
                                               int num_played_events) {
  return game_event_get_type(game_history_get_event(
             game_history, event_index)) == GAME_EVENT_TILE_PLACEMENT_MOVE &&
         event_index + 1 < num_played_events &&
         game_event_get_type(game_history_get_event(
             game_history, event_index + 1)) == GAME_EVENT_PHONY_TILES_RETURNED;
}

// The record of the history's events up to and including the one at
// target_event_index, built as the history is played through.
typedef struct BeliefSimReplay {
  BeliefRecord *record;
  int target_event_index;
  int num_played_events;
  bool supported;
  bool reached_target;
} BeliefSimReplay;

static bool belief_sim_replay_callback(const GameHistory *game_history,
                                       const Game *game, int event_index,
                                       void *user_data) {
  BeliefSimReplay *replay = (BeliefSimReplay *)user_data;
  if (event_index == 0) {
    // The record counts the tiles from the start of a game.
    const Board *board = game_get_board(game);
    if (board_get_tiles_played(board) != 0 ||
        player_get_score(game_get_player(game, 0)) != 0 ||
        player_get_score(game_get_player(game, 1)) != 0 ||
        game_get_consecutive_scoreless_turns(game) != 0) {
      replay->supported = false;
      return false;
    }
    belief_record_reset(replay->record, game);
  }
  // The position is the one the event at event_index is made from.
  const GameEvent *event = game_history_get_event(game_history, event_index);
  const game_event_t event_type = game_event_get_type(event);
  // A challenge bonus or a time penalty is in the scores of the positions
  // after it, and the return of a phony's tiles was recorded with its play.
  if (belief_sim_event_is_score_only(event_type) ||
      event_type == GAME_EVENT_PHONY_TILES_RETURNED) {
    return true;
  }
  if ((event_type != GAME_EVENT_TILE_PLACEMENT_MOVE &&
       event_type != GAME_EVENT_EXCHANGE && event_type != GAME_EVENT_PASS) ||
      game_event_get_player_index(event) !=
          game_get_player_on_turn_index(game)) {
    replay->supported = false;
    return false;
  }
  if (belief_sim_event_is_challenged_off(game_history, event_index,
                                         replay->num_played_events)) {
    // A phony taken off is a lost turn that changed nothing on the board or
    // in the bag: a pass, as ZeroBerry's analyzer records it.
    Move pass;
    move_set_as_pass(&pass);
    belief_record_add_move(replay->record, game, &pass);
  } else {
    belief_record_add_move(
        replay->record, game,
        validated_moves_get_move(game_event_get_vms(event), 0));
  }
  if (event_index == replay->target_event_index) {
    replay->reached_target = true;
    return false;
  }
  return true;
}

static int belief_sim_compare_worlds(const void *left, const void *right) {
  return memcmp(left, right, BELIEF_SIM_WORLD_BYTES);
}

static void belief_sim_tiles_to_rack(const uint8_t *tiles, int ld_size,
                                     Rack *rack) {
  rack_set_dist_size_and_reset(rack, ld_size);
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    if (tiles[tile] > 0) {
      rack_add_letters(rack, (MachineLetter)tile, tiles[tile]);
    }
  }
}

// One group of a world's tiles in the results' statistics, as the softmax
// inference records a rack it weighs (record_valid_leave_weighted in
// inference.c).
static void belief_sim_record_tiles(InferenceResults *results,
                                    inference_stat_t stat_type,
                                    const Rack *rack, double value,
                                    uint64_t draws, double weight) {
  stat_push_weighted(inference_results_get_equity_values(results, stat_type),
                     value, draws, weight);
  const int ld_size = rack_get_dist_size(rack);
  for (int ml = 0; ml < ld_size; ml++) {
    const int count = rack_get_letter(rack, ml);
    if (count > 0) {
      inference_results_add_to_letter_subtotal(results, stat_type,
                                               (MachineLetter)ml, count,
                                               INFERENCE_SUBTOTAL_DRAW, draws);
      inference_results_add_to_letter_subtotal(results, stat_type,
                                               (MachineLetter)ml, count,
                                               INFERENCE_SUBTOTAL_LEAVE, 1);
      inference_results_add_to_letter_weight_subtotal(
          results, stat_type, (MachineLetter)ml, count, weight);
    }
  }
}

static double belief_sim_leave_value(const KLV *klv, const Rack *rack) {
  if (klv == NULL || rack_get_total_letters(rack) >= (RACK_SIZE)) {
    return 0.0;
  }
  return equity_to_double(klv_get_leave_value(klv, rack));
}

// Draws the guess's worlds and writes them to the results as infer() leaves
// its racks: merged, each with its number of draws as its weight.
static void belief_sim_fill_results(BeliefSim *belief_sim, const Game *game,
                                    const uint8_t known[BELIEF_TILES],
                                    int num_known, uint64_t seed,
                                    int leave_list_capacity,
                                    InferenceResults *results,
                                    BeliefSimReport *report) {
  const BeliefGuess *guess = &belief_sim->guess;
  const BeliefMove *last_move = &belief_sim->record.last_move;
  const bool is_exchange = guess->num_exchanged > 0;
  const int num_worlds =
      is_exchange ? BELIEF_SIM_EXCHANGE_WORLDS : BELIEF_SIM_PLACEMENT_WORLDS;
  // Any nonzero state: the seed's bits mixed, so that sims seeded 1, 2, 3
  // draw unrelated worlds.
  uint64_t rng =
      (seed + UINT64_C(0x9E3779B97F4A7C15)) * UINT64_C(0xD1B54A32D192ED03);
  rng ^= rng >> 29;
  if (rng == 0) {
    rng = UINT64_C(0x9E3779B97F4A7C15);
  }
  belief_guess_sample(guess, &rng, num_worlds, belief_sim->kept,
                      belief_sim->exchanged);
  for (int world_idx = 0; world_idx < num_worlds; world_idx++) {
    uint8_t *world =
        belief_sim->worlds + (size_t)world_idx * BELIEF_SIM_WORLD_BYTES;
    memcpy(world, belief_sim->kept + (size_t)world_idx * BELIEF_TILES,
           BELIEF_TILES);
    memcpy(world + BELIEF_TILES,
           belief_sim->exchanged + (size_t)world_idx * BELIEF_TILES,
           BELIEF_TILES);
  }
  qsort(belief_sim->worlds, (size_t)num_worlds, BELIEF_SIM_WORLD_BYTES,
        belief_sim_compare_worlds);

  const int ld_size = ld_get_size(game_get_ld(game));
  const KLV *klv =
      player_get_klv(game_get_player(game, last_move->player_index));
  inference_results_reset(results, leave_list_capacity, ld_size);
  AliasMethod *alias_method = inference_results_get_alias_method(results);
  LeaveRackList *leave_rack_list =
      leave_list_capacity > 0 ? inference_results_get_leave_rack_list(results)
                              : NULL;
  // The random draw is conditioned as the guess is.
  const bool has_uniform =
      belief_dist_prepare(&belief_sim->uniform_kept, &guess->output,
                          guess->output.f_keep, guess->input.unseen,
                          guess->num_kept, 1.0) != 0 &&
      (num_known == 0 ||
       belief_dist_require(&belief_sim->uniform_kept, known) != 0);
  int worlds_without_known = 0;
  Rack kept_rack;
  Rack exchanged_rack;
  Rack whole_rack;
  double divergence = 0.0;
  int num_unique_worlds = 0;
  int run_start = 0;
  for (int world_idx = 1; world_idx <= num_worlds; world_idx++) {
    const uint8_t *world =
        belief_sim->worlds + (size_t)run_start * BELIEF_SIM_WORLD_BYTES;
    if (world_idx < num_worlds &&
        belief_sim_compare_worlds(world, belief_sim->worlds +
                                             (size_t)world_idx *
                                                 BELIEF_SIM_WORLD_BYTES) == 0) {
      continue;
    }
    const double weight = (double)(world_idx - run_start);
    run_start = world_idx;
    num_unique_worlds++;
    const uint8_t *kept = world;
    const uint8_t *exchanged = world + BELIEF_TILES;
    for (int tile = 0; tile < BELIEF_TILES && num_known > 0; tile++) {
      if (kept[tile] < known[tile]) {
        worlds_without_known += (int)weight;
        break;
      }
    }
    // The draws of the tiles that were on the rack, from the unseen tiles.
    uint64_t draws = 1;
    for (int tile = 0; tile < BELIEF_TILES; tile++) {
      const int on_rack = kept[tile] + exchanged[tile];
      if (on_rack > 0) {
        draws *= choose(guess->input.unseen[tile], (uint64_t)on_rack);
      }
    }
    belief_sim_tiles_to_rack(kept, ld_size, &kept_rack);
    const double kept_value = belief_sim_leave_value(klv, &kept_rack);
    belief_sim_record_tiles(results, INFERENCE_TYPE_LEAVE, &kept_rack,
                            kept_value, draws, weight);
    if (is_exchange) {
      belief_sim_tiles_to_rack(exchanged, ld_size, &exchanged_rack);
      rack_copy(&whole_rack, &kept_rack);
      rack_add(&whole_rack, &exchanged_rack);
      belief_sim_record_tiles(results, INFERENCE_TYPE_RACK, &whole_rack,
                              belief_sim_leave_value(klv, &whole_rack), draws,
                              weight);
      belief_sim_record_tiles(
          results, INFERENCE_TYPE_EXCHANGED, &exchanged_rack,
          belief_sim_leave_value(klv, &exchanged_rack), draws, weight);
      alias_method_add_weighted_exchange(alias_method, &kept_rack,
                                         &exchanged_rack, (int)draws, weight);
    } else {
      alias_method_add_weighted_rack(alias_method, &kept_rack, (int)draws,
                                     weight);
    }
    if (leave_rack_list != NULL) {
      leave_rack_list_insert_weighted_rack(
          &kept_rack, is_exchange ? &exchanged_rack : NULL, (int)draws,
          double_to_equity(kept_value), weight, leave_rack_list);
    }
    if (has_uniform) {
      divergence +=
          weight * (belief_dist_log_prob(&guess->kept, kept) -
                    belief_dist_log_prob(&belief_sim->uniform_kept, kept));
    }
  }

  Rack played_tiles;
  rack_set_dist_size_and_reset(&played_tiles, ld_size);
  if (!is_exchange) {
    belief_sim_tiles_to_rack(last_move->placed, ld_size, &played_tiles);
  }
  // As infer() leaves them: the tiles known to be on the rack, and the
  // unseen tiles less those.
  Rack known_tiles;
  belief_sim_tiles_to_rack(known, ld_size, &known_tiles);
  uint8_t pool[BELIEF_TILES];
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    pool[tile] = (uint8_t)(guess->input.unseen[tile] - known[tile]);
  }
  Rack unseen_tiles;
  belief_sim_tiles_to_rack(pool, ld_size, &unseen_tiles);
  inference_results_finalize(&played_tiles, &known_tiles, &unseen_tiles,
                             results, int_to_equity(last_move->score),
                             guess->num_exchanged,
                             /*equity_margin=*/0, /*interrupted=*/false);

  if (report == NULL) {
    return;
  }
  report->num_worlds = num_worlds;
  report->num_unique_worlds = num_unique_worlds;
  report->worlds_without_known = worlds_without_known;
  report->bits = has_uniform && divergence > 0.0
                     ? divergence / (double)num_worlds / log(2.0)
                     : 0.0;
  belief_dist_marginals(&guess->kept, report->kept_mean, report->kept_present);
  // The worlds as the sim draws them: each item's chance of being the one
  // its alias method returns.
  memset(report->sampled_present, 0, sizeof(report->sampled_present));
  const uint32_t num_items = alias_method->num_items;
  double *probabilities = malloc_or_die(sizeof(double) * (size_t)num_items);
  alias_method_get_sample_probabilities(alias_method, probabilities);
  for (uint32_t item_idx = 0; item_idx < num_items; item_idx++) {
    rack_decode(&alias_method->items[item_idx].rack, &kept_rack);
    for (int tile = 0; tile < BELIEF_TILES; tile++) {
      if (rack_get_letter(&kept_rack, tile) > 0) {
        report->sampled_present[tile] += probabilities[item_idx];
      }
    }
  }
  free(probabilities);
}

// The results for a tile placement that kept no tiles, of which there is
// nothing to infer: the one world, as infer() leaves it for a play of the
// whole rack. The networks are not run.
static void belief_sim_fill_kept_nothing(const BeliefSim *belief_sim,
                                         const Game *game,
                                         int leave_list_capacity,
                                         InferenceResults *results,
                                         BeliefSimReport *report) {
  const BeliefMove *last_move = &belief_sim->record.last_move;
  const int ld_size = ld_get_size(game_get_ld(game));
  inference_results_reset(results, leave_list_capacity, ld_size);
  Rack no_tiles;
  rack_set_dist_size_and_reset(&no_tiles, ld_size);
  belief_sim_record_tiles(results, INFERENCE_TYPE_LEAVE, &no_tiles, 0.0, 1,
                          1.0);
  alias_method_add_weighted_rack(inference_results_get_alias_method(results),
                                 &no_tiles, 1, 1.0);
  Rack played_tiles;
  belief_sim_tiles_to_rack(last_move->placed, ld_size, &played_tiles);
  inference_results_finalize(&played_tiles, &no_tiles, &no_tiles, results,
                             int_to_equity(last_move->score), 0,
                             /*equity_margin=*/0, /*interrupted=*/false);
  if (report != NULL) {
    report->num_worlds = 1;
    report->num_unique_worlds = 1;
  }
}

// The tiles of known_kept by tile type, and how many there are; 0 when it is
// NULL or empty, or has tiles the belief does not have.
static int belief_sim_known_tiles(const Rack *known_kept,
                                  uint8_t known[BELIEF_TILES]) {
  memset(known, 0, BELIEF_TILES);
  if (known_kept == NULL || rack_is_empty(known_kept)) {
    return 0;
  }
  int num_known = 0;
  const int dist_size = rack_get_dist_size(known_kept);
  for (int ml = 0; ml < dist_size; ml++) {
    const int count = rack_get_letter(known_kept, ml);
    if (count == 0) {
      continue;
    }
    if (ml >= BELIEF_TILES) {
      memset(known, 0, BELIEF_TILES);
      return -1;
    }
    known[ml] = (uint8_t)count;
    num_known += count;
  }
  return num_known;
}

// The rack of the player whose phony was just taken off, for
// belief_sim_infer_after_phony: their whole rack, holding the known tiles,
// with the rest a uniform draw of the unseen tiles. The networks are not run.
static belief_sim_status_t belief_sim_fill_after_phony(
    BeliefSim *belief_sim, const Game *game, const uint8_t known[BELIEF_TILES],
    int num_known, uint64_t seed, int leave_list_capacity,
    InferenceResults *results, BeliefSimReport *report) {
  BeliefGuess *guess = &belief_sim->guess;
  memset(&guess->output, 0, sizeof(guess->output));
  if (!belief_features_fill_position(&belief_sim->record, game, 0,
                                     &guess->input)) {
    return BELIEF_SIM_STATUS_NOTHING_TO_GUESS;
  }
  guess->num_kept = belief_sim->record.last_move.num_kept;
  guess->num_exchanged = 0;
  guess->uniform_weight = 1.0;
  if (!belief_dist_prepare(&guess->kept, &guess->output, guess->output.f_keep,
                           guess->input.unseen, guess->num_kept, 1.0)) {
    return BELIEF_SIM_STATUS_NOTHING_TO_GUESS;
  }
  for (int tile = 0; tile < BELIEF_TILES; tile++) {
    if (known[tile] > guess->input.unseen[tile]) {
      return BELIEF_SIM_STATUS_KNOWN_TILES;
    }
  }
  if (num_known > 0 && !belief_dist_require(&guess->kept, known)) {
    return BELIEF_SIM_STATUS_KNOWN_TILES;
  }
  if (results != NULL) {
    belief_sim_fill_results(belief_sim, game, known, num_known, seed,
                            leave_list_capacity, results, report);
  }
  return BELIEF_SIM_STATUS_PHONY_KNOWN;
}

// Infers from the BeliefSim's record, whose last move is the one to guess
// from, made from its game_before.
static belief_sim_status_t
belief_sim_infer_from_record(BeliefSim *belief_sim, const Game *game,
                             const uint8_t known[BELIEF_TILES], int num_known,
                             bool after_phony, int num_threads, uint64_t seed,
                             int leave_list_capacity, InferenceResults *results,
                             BeliefSimReport *report) {
  const int bag_after = belief_sim->record.bag_size;
  if (report != NULL) {
    report->bag_after = bag_after;
    report->num_kept = belief_sim->record.last_move.num_kept;
    report->num_exchanged = belief_sim->record.last_move.num_exchanged;
  }
  if (bag_after < BELIEF_SIM_MIN_BAG || bag_after > BELIEF_SIM_MAX_BAG) {
    return BELIEF_SIM_STATUS_BAG;
  }
  if (num_known > belief_sim->record.last_move.num_kept) {
    return BELIEF_SIM_STATUS_KNOWN_TILES;
  }
  if (after_phony) {
    return belief_sim_fill_after_phony(belief_sim, game, known, num_known, seed,
                                       leave_list_capacity, results, report);
  }

  if (belief_sim->record.last_move.num_kept == 0 &&
      belief_sim->record.last_move.num_exchanged == 0) {
    if (results != NULL) {
      belief_sim_fill_kept_nothing(belief_sim, game, leave_list_capacity,
                                   results, report);
    }
    return BELIEF_SIM_STATUS_USED;
  }

  belief_inference_set_num_threads(belief_sim->inference, num_threads);
  Timer network_timer;
  ctimer_start(&network_timer);
  const bool guessed = belief_inference_run(
      belief_sim->inference, &belief_sim->record, belief_sim->game_before, game,
      BELIEF_SIM_UNIFORM_WEIGHT, &belief_sim->guess);
  if (report != NULL) {
    report->network_seconds = ctimer_elapsed_seconds(&network_timer);
  }
  if (!guessed) {
    return BELIEF_SIM_STATUS_NOTHING_TO_GUESS;
  }
  if (num_known > 0) {
    // Exact: the tiles kept are those of the guess that hold the known ones,
    // in proportion to their chances.
    for (int tile = 0; tile < BELIEF_TILES; tile++) {
      if (known[tile] > belief_sim->guess.input.unseen[tile]) {
        return BELIEF_SIM_STATUS_KNOWN_TILES;
      }
    }
    if (!belief_dist_require(&belief_sim->guess.kept, known)) {
      return BELIEF_SIM_STATUS_KNOWN_TILES;
    }
  }
  // Without results, the caller takes the guess itself
  // (belief_sim_infer_kept).
  if (results != NULL) {
    belief_sim_fill_results(belief_sim, game, known, num_known, seed,
                            leave_list_capacity, results, report);
  }
  return BELIEF_SIM_STATUS_USED;
}

static belief_sim_status_t
belief_sim_infer_locked(BeliefSim *belief_sim, GameHistory *game_history,
                        const Game *game, const Rack *known_kept,
                        bool after_phony, int num_threads, uint64_t seed,
                        int leave_list_capacity, InferenceResults *results,
                        BeliefSimReport *report) {
  if (game_history == NULL) {
    return BELIEF_SIM_STATUS_NO_HISTORY;
  }
  if (!belief_features_supports_game(game) ||
      game_get_variant(game) != GAME_VARIANT_CLASSIC) {
    return BELIEF_SIM_STATUS_UNSUPPORTED_GAME;
  }
  uint8_t known[BELIEF_TILES];
  const int num_known = belief_sim_known_tiles(known_kept, known);
  if (num_known < 0) {
    return BELIEF_SIM_STATUS_KNOWN_TILES;
  }
  if (report != NULL) {
    report->num_known = num_known;
    memcpy(report->known, known, BELIEF_TILES);
  }
  // The move is the last move played. Score events after it (a challenge
  // bonus, a time penalty) are in the game's scores; the return of its tiles
  // as a phony leaves nothing to guess.
  const int num_played_events =
      game_history_get_num_played_events(game_history);
  int target_event_index = num_played_events - 1;
  while (target_event_index >= 0 &&
         belief_sim_event_is_score_only(game_event_get_type(
             game_history_get_event(game_history, target_event_index)))) {
    target_event_index--;
  }
  if (target_event_index < 0) {
    return BELIEF_SIM_STATUS_NO_OPPONENT_MOVE;
  }
  const bool phony_taken_off =
      game_event_get_type(game_history_get_event(
          game_history, target_event_index)) == GAME_EVENT_PHONY_TILES_RETURNED;
  if (phony_taken_off) {
    if (!after_phony) {
      return BELIEF_SIM_STATUS_PHONY;
    }
    // The phony's play, which the record reads as a pass.
    target_event_index--;
  } else if (after_phony) {
    return BELIEF_SIM_STATUS_NO_OPPONENT_MOVE;
  }
  if (target_event_index < 0 ||
      target_event_index !=
          game_history_get_most_recent_move_event_index(game_history)) {
    return BELIEF_SIM_STATUS_NO_OPPONENT_MOVE;
  }
  const GameEvent *target_event =
      game_history_get_event(game_history, target_event_index);
  if (game_event_get_player_index(target_event) ==
      game_get_player_on_turn_index(game)) {
    return BELIEF_SIM_STATUS_NO_OPPONENT_MOVE;
  }
  const game_event_t target_type =
      phony_taken_off ? GAME_EVENT_PASS : game_event_get_type(target_event);
  if (target_type == GAME_EVENT_PASS && !phony_taken_off) {
    return BELIEF_SIM_STATUS_PASS;
  }
  if (target_type != GAME_EVENT_TILE_PLACEMENT_MOVE &&
      target_type != GAME_EVENT_EXCHANGE && !phony_taken_off) {
    return BELIEF_SIM_STATUS_NO_OPPONENT_MOVE;
  }
  // Known tiles are only conditioned on for a tile placement: an exchange
  // could have thrown them back (and MAGPIE forgets them at one).
  if (num_known > 0 && target_type == GAME_EVENT_EXCHANGE) {
    return BELIEF_SIM_STATUS_KNOWN_TILES;
  }

  // The record, from the game played through from its start, and then the
  // position the move was made from.
  if (belief_sim->game_before == NULL) {
    belief_sim->game_before = game_duplicate(game);
  } else {
    game_copy(belief_sim->game_before, game);
  }
  BeliefSimReplay replay = {
      .record = &belief_sim->record,
      .target_event_index = target_event_index,
      .num_played_events = num_played_events,
      .supported = true,
      .reached_target = false,
  };
  ErrorStack *replay_errors = error_stack_create();
  game_replay_history(game_history, belief_sim->game_before,
                      belief_sim_replay_callback, &replay, replay_errors);
  if (error_stack_is_empty(replay_errors) && replay.supported &&
      replay.reached_target) {
    game_copy(belief_sim->game_before, game);
    game_play_n_events(game_history, belief_sim->game_before,
                       target_event_index, false, replay_errors);
  }
  const bool replayed = error_stack_is_empty(replay_errors) &&
                        replay.supported && replay.reached_target;
  error_stack_destroy(replay_errors);
  if (!replayed) {
    return BELIEF_SIM_STATUS_UNSUPPORTED_HISTORY;
  }
  // The position given is the one the history leaves: the move's tiles and
  // no others were added to the board.
  if (board_get_tiles_played(game_get_board(game)) !=
      board_get_tiles_played(game_get_board(belief_sim->game_before)) +
          (target_type == GAME_EVENT_TILE_PLACEMENT_MOVE
               ? belief_sim->record.last_move.tiles_played
               : 0)) {
    return BELIEF_SIM_STATUS_UNSUPPORTED_HISTORY;
  }
  return belief_sim_infer_from_record(belief_sim, game, known, num_known,
                                      phony_taken_off, num_threads, seed,
                                      leave_list_capacity, results, report);
}

bool belief_sim_infer(BeliefSim *belief_sim, GameHistory *game_history,
                      const Game *game, const Rack *known_kept, int num_threads,
                      uint64_t seed, int leave_list_capacity,
                      InferenceResults *results, BeliefSimReport *report) {
  Timer timer;
  ctimer_start(&timer);
  if (report != NULL) {
    memset(report, 0, sizeof(*report));
  }
  cpthread_mutex_lock(&belief_sim->mutex);
  const belief_sim_status_t status = belief_sim_infer_locked(
      belief_sim, game_history, game, known_kept, /*after_phony=*/false,
      num_threads, seed, leave_list_capacity, results, report);
  cpthread_mutex_unlock(&belief_sim->mutex);
  if (report != NULL) {
    report->status = status;
    report->seconds = ctimer_elapsed_seconds(&timer);
  }
  return status == BELIEF_SIM_STATUS_USED;
}

// belief_sim_infer_record, with the BeliefSim's lock held.
static belief_sim_status_t belief_sim_infer_record_locked(
    BeliefSim *belief_sim, const BeliefRecord *record, const Game *game_before,
    const Game *game, int num_threads, uint64_t seed, int leave_list_capacity,
    InferenceResults *results, BeliefSimReport *report) {
  if (!belief_features_supports_game(game) ||
      game_get_variant(game) != GAME_VARIANT_CLASSIC) {
    return BELIEF_SIM_STATUS_UNSUPPORTED_GAME;
  }
  if (record->num_moves == 0 ||
      record->last_move.player_index == game_get_player_on_turn_index(game)) {
    return BELIEF_SIM_STATUS_NO_OPPONENT_MOVE;
  }
  if (record->last_move.move_type == GAME_EVENT_PASS) {
    return BELIEF_SIM_STATUS_PASS;
  }
  belief_sim->record = *record;
  if (belief_sim->game_before == NULL) {
    belief_sim->game_before = game_duplicate(game_before);
  } else {
    game_copy(belief_sim->game_before, game_before);
  }
  const uint8_t known[BELIEF_TILES] = {0};
  return belief_sim_infer_from_record(belief_sim, game, known, 0,
                                      /*after_phony=*/false, num_threads, seed,
                                      leave_list_capacity, results, report);
}

bool belief_sim_infer_record(BeliefSim *belief_sim, const BeliefRecord *record,
                             const Game *game_before, const Game *game,
                             int num_threads, uint64_t seed,
                             int leave_list_capacity, InferenceResults *results,
                             BeliefSimReport *report) {
  Timer timer;
  ctimer_start(&timer);
  if (report != NULL) {
    memset(report, 0, sizeof(*report));
  }
  cpthread_mutex_lock(&belief_sim->mutex);
  const belief_sim_status_t status = belief_sim_infer_record_locked(
      belief_sim, record, game_before, game, num_threads, seed,
      leave_list_capacity, results, report);
  cpthread_mutex_unlock(&belief_sim->mutex);
  if (report != NULL) {
    report->status = status;
    report->seconds = ctimer_elapsed_seconds(&timer);
  }
  return status == BELIEF_SIM_STATUS_USED;
}

bool belief_sim_infer_kept(BeliefSim *belief_sim, GameHistory *game_history,
                           const Game *game, const Rack *known_kept,
                           int num_threads, BeliefDist *kept,
                           BeliefSimReport *report) {
  Timer timer;
  ctimer_start(&timer);
  BeliefSimReport local_report;
  if (report == NULL) {
    report = &local_report;
  }
  memset(report, 0, sizeof(*report));
  cpthread_mutex_lock(&belief_sim->mutex);
  const belief_sim_status_t status = belief_sim_infer_locked(
      belief_sim, game_history, game, known_kept, /*after_phony=*/false,
      num_threads, /*seed=*/0, /*leave_list_capacity=*/0, /*results=*/NULL,
      report);
  if (status == BELIEF_SIM_STATUS_USED) {
    if (belief_sim->record.last_move.num_kept == 0 &&
        belief_sim->record.last_move.num_exchanged == 0) {
      memset(kept, 0, sizeof(*kept));
    } else {
      *kept = belief_sim->guess.kept;
      belief_dist_marginals(kept, report->kept_mean, report->kept_present);
    }
  }
  cpthread_mutex_unlock(&belief_sim->mutex);
  report->status = status;
  report->seconds = ctimer_elapsed_seconds(&timer);
  return status == BELIEF_SIM_STATUS_USED;
}

bool belief_sim_infer_after_phony(BeliefSim *belief_sim,
                                  GameHistory *game_history, const Game *game,
                                  const Rack *known_kept, uint64_t seed,
                                  int leave_list_capacity,
                                  InferenceResults *results,
                                  BeliefSimReport *report) {
  Timer timer;
  ctimer_start(&timer);
  BeliefSimReport local_report;
  if (report == NULL) {
    report = &local_report;
  }
  memset(report, 0, sizeof(*report));
  cpthread_mutex_lock(&belief_sim->mutex);
  const belief_sim_status_t status = belief_sim_infer_locked(
      belief_sim, game_history, game, known_kept, /*after_phony=*/true,
      /*num_threads=*/1, seed, leave_list_capacity, results, report);
  cpthread_mutex_unlock(&belief_sim->mutex);
  report->status = status;
  report->seconds = ctimer_elapsed_seconds(&timer);
  return status == BELIEF_SIM_STATUS_PHONY_KNOWN;
}
