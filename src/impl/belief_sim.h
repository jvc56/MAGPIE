#ifndef BELIEF_SIM_H
#define BELIEF_SIM_H

#include "../def/belief_defs.h"
#include "../ent/belief_net.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/inference_results.h"
#include "../ent/rack.h"
#include "../util/io_util.h"
#include "belief_features.h"
#include <stdbool.h>
#include <stdint.h>

// The belief inference (belief_inference.h) as a sim's source of the
// opponent's racks, in place of the inference of inference.h (-ibelief).
//
// A sim draws the tiles the opponent kept after their last move from an
// InferenceResults' alias method. Here the results are filled from the
// belief network's distribution instead of from a softmax over the racks the
// opponent could have held: worlds are drawn from the distribution, identical
// worlds are merged, and each goes in the alias method with its number of
// draws as its weight. For an exchange a world is the tiles kept and the
// tiles thrown back, which the sim returns to the bag as it does for the
// softmax inference of an exchange.
//
// The networks of a lexicon are two files beside its word graph,
// <data path>/lexica/<lexicon>.belief and <lexicon>.beliefobs. They fit
// English games on a 15 by 15 board with racks of 7.

enum {
  // Worlds drawn for a tile placement and for an exchange. The chance of a
  // letter among the tiles kept is then off by at most 0.002 and 0.004 (one
  // standard deviation) from sampling. An exchange draws fewer: each set of
  // tiles kept has its own distribution over the tiles thrown back to
  // prepare.
  BELIEF_SIM_PLACEMENT_WORLDS = 65536,
  BELIEF_SIM_EXCHANGE_WORLDS = 16384,
  // The bag sizes after the move that the network guesses from.
  BELIEF_SIM_MIN_BAG = 1,
  BELIEF_SIM_MAX_BAG = 86,
};

// The chance of the uniform world (belief_inference.h), as ZeroBerry has it.
#define BELIEF_SIM_UNIFORM_WEIGHT (154.0 / 1024.0)

typedef enum {
  // The results hold the belief's worlds.
  BELIEF_SIM_STATUS_USED,
  // Nothing was written to the results, and the caller infers as it would
  // without the belief:
  BELIEF_SIM_STATUS_NO_HISTORY,
  BELIEF_SIM_STATUS_UNSUPPORTED_GAME,
  BELIEF_SIM_STATUS_NO_OPPONENT_MOVE,
  BELIEF_SIM_STATUS_PASS,
  BELIEF_SIM_STATUS_PHONY,
  BELIEF_SIM_STATUS_UNSUPPORTED_HISTORY,
  BELIEF_SIM_STATUS_KNOWN_TILES,
  BELIEF_SIM_STATUS_BAG,
  BELIEF_SIM_STATUS_NOTHING_TO_GUESS,
  // belief_sim_infer_after_phony filled the results.
  BELIEF_SIM_STATUS_PHONY_KNOWN,
  // For a caller's report of an inference that did not ask the networks.
  BELIEF_SIM_STATUS_NOT_ASKED,
} belief_sim_status_t;

// What a belief inference found, for logs and checks.
typedef struct BeliefSimReport {
  belief_sim_status_t status;
  // The whole inference, and its part in the networks
  // (belief_inference_run).
  double seconds;
  double network_seconds;
  // Tiles in the bag after the move, and the mover's tiles kept and thrown
  // back.
  int bag_after;
  int num_kept;
  int num_exchanged;
  // Worlds drawn, and how many different ones the sim draws from.
  int num_worlds;
  int num_unique_worlds;
  // By tile type (blank, then A to Z): the exact expected count of each
  // among the tiles kept and the exact chance that it is there at all
  // (belief_dist_marginals), and that chance among the worlds the sim draws,
  // as its alias method draws them.
  double kept_mean[BELIEF_TILES];
  double kept_present[BELIEF_TILES];
  double sampled_present[BELIEF_TILES];
  // How far the distribution over the tiles kept is from a random draw of
  // them: its Kullback-Leibler divergence in bits, estimated over the worlds
  // drawn from the exact probabilities of each.
  double bits;
  // Tiles the guess was required to keep (known_kept), and how many of the
  // worlds drawn did not keep all of them (none, when it is used).
  int num_known;
  uint8_t known[BELIEF_TILES];
  int worlds_without_known;
} BeliefSimReport;

// A BeliefSim (belief_defs.h) is the networks of one lexicon and the scratch
// space of their inferences. One inference runs at a time: belief_sim_infer
// holds a lock for its length.

// Loads the networks of the lexicon from the data paths. Returns NULL, with
// the reason on the error stack, when the build or the lexicon has none: a
// board that is not 15 by 15 or racks that are not of 7, or a missing or
// unusable file.
BeliefSim *belief_sim_create(const char *data_paths, const char *lexicon_name,
                             ErrorStack *error_stack);
// A BeliefSim with the networks of another, which must outlive it, and scratch
// space of its own, so that the two can infer at once.
BeliefSim *belief_sim_create_sharing_networks(const BeliefSim *belief_sim);
void belief_sim_destroy(BeliefSim *belief_sim);
const char *belief_sim_get_lexicon_name(const BeliefSim *belief_sim);

// Why an inference was not made, in a few words; "used" for one that was.
const char *belief_sim_status_get_name(belief_sim_status_t status);

// Infers the tiles the opponent of the player on turn in game kept from
// their last move, the last event played of game_history, into results, as
// infer() leaves them for a sim: the alias method holds the worlds, and the
// statistics the tiles kept and thrown back.
//
// game is the position after the move, with a rack for the player on turn
// that it knows in full. The game history is played through from its start
// for the public record the networks read, so it must start from an empty
// board. Its moves are tile placements, exchanges and passes. A tile
// placement challenged off (a phony whose tiles were returned) is read as a
// pass, as ZeroBerry's analyzer records one, and events that only change
// scores (a challenge bonus, a time penalty) are not moves: the game's scores
// hold them. The move is the history's last played move, after which only
// such score events may come; it must be a tile placement or an exchange
// that leaves 1 to 86 tiles in the bag and was not challenged off.
// num_threads is spread over the observer network's positions, and seed
// seeds the draw of the worlds.
//
// known_kept, which may be NULL or empty, holds tiles the mover is known to
// have kept (tiles of a phony taken off earlier that they have not played
// since): the guess is then conditioned exactly on the tiles kept holding
// them (belief_dist_require), and every world drawn keeps them. A tile
// placement only; it fails with BELIEF_SIM_STATUS_KNOWN_TILES for an
// exchange or when no guess can hold them.
//
// A tile placement that kept no tiles leaves nothing to infer: the results
// are then the one world of no tiles kept, as infer() leaves them, without
// running the networks (report->num_kept and num_worlds say so). Otherwise
// that move would go to infer(), which first brings its carry-over up to
// date with every earlier play the belief inferred in its place.
//
// Returns whether the results were filled. When they were not, they are
// untouched, and report->status says why. report may be NULL.
bool belief_sim_infer(BeliefSim *belief_sim, GameHistory *game_history,
                      const Game *game, const Rack *known_kept, int num_threads,
                      uint64_t seed, int leave_list_capacity,
                      InferenceResults *results, BeliefSimReport *report);

// The same inference for a caller that keeps the game's record itself as it
// plays (belief_features.h), as autoplay does, and so has no history to play
// through. The record's last move is the opponent's, made from game_before.
// Both games may hold racks the player on turn does not know: like the record,
// the networks' inputs read neither the opponent's rack nor the bag.
bool belief_sim_infer_record(BeliefSim *belief_sim, const BeliefRecord *record,
                             const Game *game_before, const Game *game,
                             int num_threads, uint64_t seed,
                             int leave_list_capacity, InferenceResults *results,
                             BeliefSimReport *report);

// The same inference, with the same conditions, for a caller that wants the
// distribution over the tiles kept itself (the pre-endgame solver,
// belief_peg.h): copies it to *kept, whose keep is the number of tiles kept
// and unseen the tiles it was drawn from, and draws no worlds. A tile
// placement that kept no tiles leaves *kept all zero (keep 0) without running
// the networks. An exchange gives its tiles kept, not the tiles thrown back.
// With known_kept, the distribution is conditioned on them, as above.
// Returns whether *kept was filled; report->status says why not.
bool belief_sim_infer_kept(BeliefSim *belief_sim, GameHistory *game_history,
                           const Game *game, const Rack *known_kept,
                           int num_threads, BeliefDist *kept,
                           BeliefSimReport *report);

// For the turn right after the opponent's phony was taken off, which
// belief_sim_infer leaves alone (BELIEF_SIM_STATUS_PHONY): their rack, which
// holds the phony's tiles (known_kept) and is otherwise a uniform draw of the
// unseen tiles, as ZeroBerry's analyzer falls back to its uniform draw for a
// withdrawn phony. The networks are not run. The results hold whole racks as
// the tiles kept of a pass (no tiles played, score 0). The history's last
// moves must be the phony and its return, after which only score events may
// come. Returns whether the results were filled
// (BELIEF_SIM_STATUS_PHONY_KNOWN); report->status says why not.
bool belief_sim_infer_after_phony(BeliefSim *belief_sim,
                                  GameHistory *game_history, const Game *game,
                                  const Rack *known_kept, uint64_t seed,
                                  int leave_list_capacity,
                                  InferenceResults *results,
                                  BeliefSimReport *report);

#endif
