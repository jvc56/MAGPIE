#ifndef TOPK_SEARCH_H
#define TOPK_SEARCH_H

#include "../ent/equity.h"
#include "../ent/game.h"
#include "../ent/move.h"
#include <stdbool.h>
#include <stdint.h>

// Research (lab/bingo_window): top-K greedy search, an evaluator of a position
// whose bag is empty that sits between a greedy playout and an endgame solve.
//
// At each of the first `depth` plies the side to move tries its `width` best
// moves by static equity (the pass is one of them when it ranks among them,
// which with an empty bag is when the side has fewer than `width` tile
// placements), and from there on both sides play their best static move to
// the end of the game. The value of a finished game is its final spread, and
// the search is a negamax of those. With a width of 1 it is the greedy
// playout itself, whatever the depth.
//
// A node's moves come from one generation into a list of `width` moves, which
// keeps the best `width` and prunes against the worst of them, and are then
// sorted. The greedy plies generate the one best move, as the engine's greedy
// playouts do (get_top_equity_move), so that a width of 1 plays those
// playouts move for move.
//
// The search plays on the caller's game and takes every move back before it
// returns (play_move_incremental and unplay_move_incremental, the endgame
// solver's pair, which need the empty bag: no tile is drawn). The game ends by
// the game's own rules: after its own number of scoreless turns, with the
// same rack penalties and going-out bonus as play_move gives.
//
// A search holds its move lists and undo records, so a node allocates
// nothing. It is not thread safe: give each worker thread its own, with its
// own game.

enum {
  TOPK_SEARCH_MAX_WIDTH = 16,
  TOPK_SEARCH_MAX_DEPTH = 8,
  // The most greedy plies played below the searched plies. No playout gets
  // there with RACK_SIZE 7: a side passes only when it has no play, so two
  // passes in a row are the start of the scoreless turns that end the game,
  // and the at most 13 tile placements each follow at most one pass.
  TOPK_SEARCH_MAX_PLAYOUT_PLIES = 40,
};

typedef struct TopkSearch TopkSearch;

// What a search's calls have done since it was created.
typedef struct TopkSearchCounts {
  uint64_t searches;
  // Moves played, in the searched plies and in the playouts.
  uint64_t moves_played;
  // Generations of a node's best `width` moves, and of a single best move.
  uint64_t node_generations;
  uint64_t best_generations;
  // Greedy playouts, and nodes that stopped at an alpha-beta cutoff.
  uint64_t playouts;
  uint64_t cutoffs;
} TopkSearchCounts;

// width from 1 to TOPK_SEARCH_MAX_WIDTH, depth from 0 to
// TOPK_SEARCH_MAX_DEPTH. With alpha_beta the negamax prunes, which changes
// neither the value nor the first move.
TopkSearch *topk_search_create(int width, int depth, bool alpha_beta);
void topk_search_destroy(TopkSearch *search);
int topk_search_get_width(const TopkSearch *search);
int topk_search_get_depth(const TopkSearch *search);
const TopkSearchCounts *topk_search_get_counts(const TopkSearch *search);

// The value of game for the player on turn: the final spread the search
// reaches, in equity units. The bag must be empty and the game not over.
// first_move, when non-NULL, receives the move the value comes from: of the
// root's moves in static equity order, the first with the best value. The
// game is left as it was.
Equity topk_search_value(TopkSearch *search, Game *game, Move *first_move);

// Reads "K,D" (a width and a depth, as MAGPIE_PEG_TOPK gives them). Returns
// false, leaving width and depth alone, when text is NULL or empty; dies on
// any other text that is not two numbers in range.
bool topk_search_parse_settings(const char *text, int *width, int *depth);

#endif
