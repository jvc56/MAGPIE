#include "endgame_rack_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/config_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/bonus_square.h"
#include "../src/ent/data_filepaths.h"
#include "../src/ent/endgame_results.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/transposition_table.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/endgame.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/str/letter_distribution_string.h"
#include "../src/str/move_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_util.h"
#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Tests of the endgame solver that assume nothing of the rack's size, for any
// RACK_SIZE from 2 to 8 and either board. The solver's values are compared with
// those of a brute-force solver kept in this file, which is meant to be simple
// enough to be believed on reading: it plays every play the ordinary move
// generator lists, and passes, to the end of the game.
//
// It shares two things with the solver: the end of the game (play_move) and the
// generator, which lists small moves for the solver from the same word graph.
// The first is checked by positions worked out by hand. For the second, the
// plays of every position dealt are compared with those that the wordmap gives,
// and in a few positions every play listed is validated and every one-tile play
// is tried. The wordmap's generator has its own way to find words but shares
// the squares to play from and the scores. There are no wordmaps for boards of
// 21, nor here for Polish, so there a longer play that the generator misses can
// go unseen.
//
// The positions come from static self-play, mostly down to an empty bag, after
// which the unseen tiles are dealt out again, some of them dropped, so that the
// brute force can finish. Those dropped are in no rack and not in the bag
// either, so a position is loaded with load_position, which empties the bag.
// Everything is seeded: a run deals the same positions on any machine. Only the
// solves with three threads can go another way each time.

#define DEFAULT_RACK_TEST_LEXICON "CSW21"

enum {
  // Three tiles, or what a smaller rack holds.
  SMALL_RACK_SIZE = RACK_SIZE < 3 ? RACK_SIZE : 3,
  // The turns in a row of one tile each that make a full rack's line long.
  LONG_ONE_TILE_RUN = RACK_SIZE / 2,
  RACK_TEST_CGP_SIZE = 2048,
  // Every tile either player places, plus the passes between them, under the
  // game's own limit on scoreless turns.
  BRUTE_MAX_PLIES = (2 * RACK_SIZE + 1) * MAX_SCORELESS_TURNS + 2,
  BRUTE_MOVE_CAPACITY = 1 << 15,
  BRUTE_MEMO_POWER = 18,
  BRUTE_MEMO_SIZE = 1 << BRUTE_MEMO_POWER,
  // The most nodes any position may take, which leaves the memo a quarter free.
  BRUTE_NODE_ROOM = BRUTE_MEMO_SIZE / 4 * 3,
  // The tiles placed since the root, player one's rack, the player on turn with
  // the scoreless turns, and the kind of search.
  BRUTE_KEY_WORDS = 2 * RACK_SIZE + RACK_SIZE + 2,
  // The plies left that brute_best_case's entries carry, no real depth.
  BRUTE_BEST_CASE_DEPTH = 1000,
  BRUTE_INFINITY = 1 << 29,
  // See brute_best_case. 0 once the solver charges for them once.
  SOLVER_DOUBLES_TILES_LEFT_IN_PLAYOUTS = 1,
  // The solver's value and first move are right, but the line it gives after
  // that move can hold a move that throws points away: where abdada_negamax
  // passes over a move by its bound (keep_one_bound, out_reply_bound), it
  // raises the node's value to the bound and leaves the line of the move it had
  // before, which is worth less. So a line may fall short of its value, in at
  // most WRONG_LINES_SPARE lines of a group and one more in WRONG_LINE_RARITY.
  // Of 310,145 lines from many seeds, 64 did. 0 once the solver drops the line.
  // With three threads that alone still leaves a wrong line now and then, as in
  // turn=1,cgp=15/15/15/15/15/15/15/7RUGBY3/15/15/15/15/15/15/15 CCEGMMS/Z
  // 400/400 0, about once in 40 solves.
  SOLVER_CAN_GIVE_WRONG_LINES = 1,
  WRONG_LINES_SPARE = 3,
  WRONG_LINE_RARITY = 200,
  // An exhaustive solve that ranks several moves proves the best one's value,
  // often at a depth short of the longest line, and then solves the others
  // again only to that depth (endgame_solve gives extract_multi_pvs the depth
  // it stopped at, where the results have the depth asked for). So the value
  // it shows for a move below the best can be a guess, and one too high can put
  // the move first. With RACK_SIZE 7, of the four moves ranked in
  // turn=2,cgp=15/15/15/15/15/15/15/5BOH7/15/15/15/15/15/15/15 K/ACFMV 400/400
  // 0
  // the last is worth 43 and shown as 45, and in
  // l1=NWL23,l2=NWL23,cgp=15/15/15/15/15/15/5NAN7/5AHA7/15/15/15/15/15/15/15
  // CCLMUV/Z 400/400 0
  // the one shown first, as 42, is worth 35, the best being worth 37. So a move
  // of several ranked may have a wrong value, in at most WRONG_RANKS_SPARE of a
  // group's and one more in WRONG_RANK_RARITY. 0 once they are solved to the
  // end.
  SOLVER_CAN_MISVALUE_RANKED_MOVES = 1,
  WRONG_RANKS_SPARE = 1,
  WRONG_RANK_RARITY = 2000,
  // The tiles of both racks and as many held back from the game, or one more.
  MAX_UNSEEN_TILES = 4 * RACK_SIZE + 1,
  // The nodes to spend on a search with neither the memo nor alpha-beta.
  PLAIN_SEARCH_NODES = 20000,
  PLAIN_SEARCH_MIN_NODES = 100,
  AGREEMENT_MIN_NODES = 30,
  // The nodes for the bounds of every depth of a position.
  DEPTHS_NODE_LIMIT = 6000,
  // The fewest of KNOWN_POSITIONS that fit any build.
  MIN_KNOWN_POSITIONS = 2,
  // How often the unseen tiles of a game are dealt anew for each kind.
  STUCK_DEALS_PER_KIND = 20,
  // The full racks against a stuck tile to find.
  STUCK_FULL_RACKS = 5,
  BONUS_DEALS_PER_GAME = 20,
  // Fewer on a larger board, in proportion to its squares, as each takes
  // longer.
  WORD_BOARD_POSITIONS = 1500 * 225 / (BOARD_DIM * BOARD_DIM),
  WORD_BOARD_DEPTH_CHECKS = 40 * 225 / (BOARD_DIM * BOARD_DIM),
  // Fewer again of racks above the default size, whose plays are far more. With
  // the sanitizers they take over a minute, but only that build has the
  // engine's own asserts, which check the plays of the incremental lists: six
  // positions showed a mistake planted there that four, and all the other
  // groups, did not.
  FULL_RACK_POSITIONS =
      (RACK_SIZE > DEFAULT_RACK_SIZE ? 6 : 12) * 225 / (BOARD_DIM * BOARD_DIM),
  WORD_BOARD_DEALS = 20,
  // One word board in so many has a full rack for the player on turn, and one
  // for the opponent.
  FULL_RACK_DEAL_RARITY = 32,
  MAX_WORD_BOARD_LETTERS = 4,
  FULL_RACK_MAX_DEPTH = 2,
  // The lines kept of those that a solve reports after each depth.
  MAX_REPORTED_LINES = 200,
  // The plays of RACK_SIZE tiles or one less compared in each position.
  BONUS_PLAYS_COMPARED = 20,
  // The root moves whose own values are asked for in a position.
  PLAYED_MOVES_CHECKED = 3,
  LEXICA_POSITIONS = 300,
  LAST_ENGLISH_LETTER = 26,
  MIN_LATE_LETTER_LINES = 2,
  // The games a group may go through, for each time `scale` is wanted. Of all
  // rack sizes and both boards the most any took was 43,216 with a RACK_SIZE of
  // 2, whose positions seldom hold much to search, and 1,742 with more.
  MAX_GAMES_TRIED = RACK_SIZE == 2 ? 400000 : 10000,
  // The checks that may be given up for want of nodes: this many in a group and
  // one more in UNFINISHED_CHECK_RARITY positions.
  UNFINISHED_CHECKS_SPARE = 2,
  UNFINISHED_CHECK_RARITY = 500,
  MAX_KINDS = 16,
  MAX_DEALT_SCORE = 800,
  NUM_OPENING_PAIRS = 8,
  RACK_TEST_THREADS = 3,
  RACK_TEST_RANKED_MOVES = 4,
  // 2^18 entries of 16 bytes, and 2^6.
  RACK_TEST_TABLE_POWER = 18,
  RACK_TEST_TINY_TABLE_POWER = 6,
  RACK_TEST_SMALL_MOVE_ARENA = 1 << 16,
};

// ---------------------------------------------------------------------------
// The brute force.
// ---------------------------------------------------------------------------

typedef enum {
  BRUTE_BOUND_NONE,
  BRUTE_BOUND_EXACT,
  BRUTE_BOUND_LOWER,
  BRUTE_BOUND_UPPER,
} brute_bound_t;

typedef struct BruteKey {
  uint16_t words[BRUTE_KEY_WORDS];
} BruteKey;

typedef struct BruteMemoEntry {
  BruteKey key;
  uint32_t generation;
  Equity value;
  brute_bound_t bound;
} BruteMemoEntry;

typedef struct BruteForce {
  // games[0] is the root, and games[ply] the position after ply moves.
  Game *games[BRUTE_MAX_PLIES];
  MoveList *move_list;
  BruteMemoEntry *memo;
  uint32_t memo_generation;
  // Off, the search is plain minimax over the whole tree.
  bool uses_memo;
  bool uses_alpha_beta;
  // The player who may only pass, or -1.
  int frozen_player;
  int nodes;
  int node_limit;
  // Set once node_limit is passed; every value since is meaningless.
  bool gave_up;
} BruteForce;

static BruteForce *brute_create(void) {
  BruteForce *brute = calloc_or_die(1, sizeof(BruteForce));
  brute->move_list = move_list_create(BRUTE_MOVE_CAPACITY);
  brute->memo = calloc_or_die(BRUTE_MEMO_SIZE, sizeof(BruteMemoEntry));
  brute->uses_memo = true;
  brute->uses_alpha_beta = true;
  brute->frozen_player = -1;
  return brute;
}

static void brute_destroy(BruteForce *brute) {
  for (int ply = 0; ply < BRUTE_MAX_PLIES; ply++) {
    game_destroy(brute->games[ply]);
  }
  move_list_destroy(brute->move_list);
  free(brute->memo);
  free(brute);
}

static void brute_set_game(BruteForce *brute, int ply, const Game *game) {
  assert(ply < BRUTE_MAX_PLIES);
  if (brute->games[ply] == NULL) {
    brute->games[ply] = game_duplicate(game);
  } else {
    game_copy(brute->games[ply], game);
  }
}

// Starts afresh from `game`, with at most `node_limit` nodes to search. With
// two_passes_end, two passes in a row end the game, which is how the solver
// plays (game_set_endgame_solving_mode); without, the game's own limit of
// MAX_SCORELESS_TURNS holds.
static void brute_set_root(BruteForce *brute, const Game *game,
                           bool two_passes_end, int node_limit) {
  assert(!game_over(game));
  brute_set_game(brute, 0, game);
  if (two_passes_end) {
    game_set_endgame_solving_mode(brute->games[0]);
  }
  brute->memo_generation++;
  brute->nodes = 0;
  brute->node_limit = node_limit;
  brute->gave_up = false;
}

static Equity spread_of(const Game *game, int player_idx) {
  return player_get_score(game_get_player(game, player_idx)) -
         player_get_score(game_get_player(game, 1 - player_idx));
}

// Plays `move` in games[ply] to make games[ply + 1], with the game's ordinary
// play_move, and returns how much better off it leaves the player making it,
// the penalties or bonus of a finished game included.
static Equity brute_play(BruteForce *brute, int ply, const Move *move) {
  const int mover = game_get_player_on_turn_index(brute->games[ply]);
  brute_set_game(brute, ply + 1, brute->games[ply]);
  play_move(move, brute->games[ply + 1], NULL);
  return spread_of(brute->games[ply + 1], mover) -
         spread_of(brute->games[ply], mover);
}

static int compare_moves_for_brute(const void *left, const void *right) {
  const int comparison = compare_moves((const Move *)left, (const Move *)right,
                                       /*allow_duplicates=*/true);
  if (comparison < 0) {
    return 0;
  }
  return comparison == 1 ? -1 : 1;
}

// Every legal play, most promising first: going out, and then by score. The
// order changes only how soon alpha-beta cuts off. compare_moves settles ties,
// so the order, and the nodes searched, are the same on any machine. Gives up,
// returning NULL and no plays, when there are more than it has room for. The
// caller frees the plays.
static Move *brute_generate(BruteForce *brute, const Game *game,
                            int *num_moves) {
  const int mover = game_get_player_on_turn_index(game);
  MoveList *move_list = brute->move_list;
  if (mover == brute->frozen_player) {
    Move *pass = malloc_or_die(sizeof(Move));
    move_set_as_pass(pass);
    *num_moves = 1;
    return pass;
  }
  const MoveGenArgs args = {
      .game = game,
      .move_list = move_list,
      .move_record_type = MOVE_RECORD_ALL,
      .move_sort_type = MOVE_SORT_SCORE,
      .override_kwg = NULL,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
      .disable_pat = true,
  };
  generate_moves(&args);
  *num_moves = move_list_get_count(move_list);
  if (*num_moves >= BRUTE_MOVE_CAPACITY) {
    brute->gave_up = true;
    *num_moves = 0;
    return NULL;
  }
  const int rack_tiles =
      rack_get_total_letters(player_get_rack(game_get_player(game, mover)));
  Move *moves = malloc_or_die(sizeof(Move) * (size_t)*num_moves);
  int num_passes = 0;
  for (int move_idx = 0; move_idx < *num_moves; move_idx++) {
    Move *move = &moves[move_idx];
    *move = *move_list_get_move(move_list, move_idx);
    Equity order = move_get_score(move);
    if (move_get_type(move) == GAME_EVENT_PASS) {
      order = -1;
      num_passes++;
    } else if (move_get_tiles_played(move) == rack_tiles) {
      order += int_to_equity(1000);
    }
    move_set_equity(move, order);
  }
  assert(num_passes == 1);
  qsort(moves, (size_t)*num_moves, sizeof(Move), compare_moves_for_brute);
  return moves;
}

// Everything the rest of the game depends on: the tiles placed since the root,
// player one's rack (which with those leaves only one rack for player two),
// whose turn it is and the scoreless turns so far. Not the scores, as values
// count from the position on. Kept whole, so two positions never share a key.
// `search_kind` keeps apart the values of different searches: 0 for the game's.
static void brute_make_key(const BruteForce *brute, const Game *game,
                           int search_kind, BruteKey *key) {
  memset(key, 0, sizeof(*key));
  const Board *board = game_get_board(game);
  const Board *root_board = game_get_board(brute->games[0]);
  int num_placed = 0;
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      const MachineLetter ml = board_get_letter(board, row, col);
      if (ml == board_get_letter(root_board, row, col)) {
        continue;
      }
      assert(num_placed < 2 * RACK_SIZE);
      const int square = row * BOARD_DIM + col;
      const int letter = get_unblanked_machine_letter(ml);
      assert(letter < 64);
      key->words[num_placed++] =
          (uint16_t)((square << 7) | (get_is_blanked(ml) ? 64 : 0) | letter);
    }
  }
  const Rack *rack = player_get_rack(game_get_player(game, 0));
  int num_letters = 0;
  for (int ml = 0; ml < rack_get_dist_size(rack); ml++) {
    for (int count = 0; count < rack_get_letter(rack, ml); count++) {
      key->words[2 * RACK_SIZE + num_letters++] = (uint16_t)(ml + 1);
    }
  }
  key->words[BRUTE_KEY_WORDS - 2] =
      (uint16_t)(2 * game_get_consecutive_scoreless_turns(game) +
                 game_get_player_on_turn_index(game));
  key->words[BRUTE_KEY_WORDS - 1] = (uint16_t)search_kind;
}

// The slot that holds `key` in this generation, or the one to put it in.
static BruteMemoEntry *brute_find_entry(const BruteForce *brute,
                                        const BruteKey *key) {
  uint64_t hash = UINT64_C(14695981039346656037);
  for (int word_idx = 0; word_idx < BRUTE_KEY_WORDS; word_idx++) {
    hash = (hash ^ key->words[word_idx]) * UINT64_C(1099511628211);
  }
  uint64_t slot = (hash ^ (hash >> 29)) & (BRUTE_MEMO_SIZE - 1);
  while (true) {
    BruteMemoEntry *entry = &brute->memo[slot];
    if (entry->generation != brute->memo_generation ||
        memcmp(&entry->key, key, sizeof(*key)) == 0) {
      return entry;
    }
    slot = (slot + 1) & (BRUTE_MEMO_SIZE - 1);
  }
}

static void brute_remember(const BruteForce *brute, const BruteKey *key,
                           Equity value, brute_bound_t bound) {
  BruteMemoEntry *entry = brute_find_entry(brute, key);
  entry->key = *key;
  entry->generation = brute->memo_generation;
  entry->value = value;
  entry->bound = bound;
}

// What the player on turn in games[ply] gains on the opponent from there to the
// end of the game, both playing as well as they can. Fail-soft: a result at or
// below alpha is an upper bound, and one at or above beta a lower bound.
static Equity brute_search(BruteForce *brute, int ply, Equity alpha,
                           Equity beta) {
  const Game *game = brute->games[ply];
  if (game_over(game)) {
    return 0; // the last move's gain counted the tiles left
  }
  brute->nodes++;
  if (brute->nodes > brute->node_limit) {
    brute->gave_up = true;
  }
  if (brute->gave_up) {
    return 0;
  }
  BruteKey key = {{0}};
  if (brute->uses_memo) {
    brute_make_key(brute, game, 0, &key);
    const BruteMemoEntry *entry = brute_find_entry(brute, &key);
    if (entry->generation == brute->memo_generation &&
        (entry->bound == BRUTE_BOUND_EXACT ||
         (entry->bound == BRUTE_BOUND_LOWER && entry->value >= beta) ||
         (entry->bound == BRUTE_BOUND_UPPER && entry->value <= alpha))) {
      return entry->value;
    }
  }
  int num_moves = 0;
  Move *moves = brute_generate(brute, game, &num_moves);
  Equity best = -BRUTE_INFINITY;
  Equity raised_alpha = alpha;
  for (int move_idx = 0; move_idx < num_moves && !brute->gave_up; move_idx++) {
    const Equity gain = brute_play(brute, ply, &moves[move_idx]);
    const Equity value =
        gain - brute_search(brute, ply + 1, gain - beta, gain - raised_alpha);
    if (value > best) {
      best = value;
    }
    if (brute->uses_alpha_beta) {
      if (best > raised_alpha) {
        raised_alpha = best;
      }
      if (raised_alpha >= beta) {
        break;
      }
    }
  }
  free(moves);
  if (brute->gave_up) {
    return 0;
  }
  if (brute->uses_memo) {
    brute_bound_t bound = BRUTE_BOUND_EXACT;
    if (best <= alpha) {
      bound = BRUTE_BOUND_UPPER;
    } else if (best >= beta) {
      bound = BRUTE_BOUND_LOWER;
    }
    brute_remember(brute, &key, best, bound);
  }
  return best;
}

static Equity brute_value(BruteForce *brute, int ply) {
  return brute_search(brute, ply, -BRUTE_INFINITY, BRUTE_INFINITY);
}

// Whether a move of games[ply] is worth at least `target`.
static bool brute_move_reaches(BruteForce *brute, int ply, const Move *move,
                               Equity target) {
  const Equity gain = brute_play(brute, ply, move);
  return gain -
             brute_search(brute, ply + 1, gain - target, gain - target + 1) >=
         target;
}

// The most `player_idx` could gain from games[ply] to the end of the game if
// both players played for it: no line of play from there is worth more.
//
// A search that stops short of the end guesses the rest by playing it out, and
// where that ends on passes the solver charges each player for the tiles they
// hold as if there were more play to come, twice their value, though the game
// charges their value once (negamax_greedy_leaf_playout in endgame.c). That is
// more than any play can bring, so with
// SOLVER_DOUBLES_TILES_LEFT_IN_PLAYOUTS such an ending is worth here whichever
// of the two is more. An exhaustive search has no such guesses.
static Equity brute_best_case(BruteForce *brute, int ply, int player_idx) {
  const Game *game = brute->games[ply];
  if (game_over(game)) {
    Equity doubled = 0;
    if (SOLVER_DOUBLES_TILES_LEFT_IN_PLAYOUTS &&
        game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS) {
      const LetterDistribution *ld = game_get_ld(game);
      doubled =
          rack_get_score(
              ld, player_get_rack(game_get_player(game, 1 - player_idx))) -
          rack_get_score(ld,
                         player_get_rack(game_get_player(game, player_idx)));
    }
    return doubled > 0 ? doubled : 0;
  }
  BruteKey key = {{0}};
  brute_make_key(brute, game, 2 * BRUTE_BEST_CASE_DEPTH + player_idx, &key);
  const BruteMemoEntry *entry = brute_find_entry(brute, &key);
  if (entry->generation == brute->memo_generation) {
    return entry->value;
  }
  brute->nodes++;
  if (brute->nodes > brute->node_limit) {
    brute->gave_up = true;
  }
  if (brute->gave_up) {
    return 0;
  }
  const bool player_on_turn = game_get_player_on_turn_index(game) == player_idx;
  int num_moves = 0;
  Move *moves = brute_generate(brute, game, &num_moves);
  Equity best = -BRUTE_INFINITY;
  for (int move_idx = 0; move_idx < num_moves && !brute->gave_up; move_idx++) {
    const Equity gain = brute_play(brute, ply, &moves[move_idx]);
    const Equity value = (player_on_turn ? gain : -gain) +
                         brute_best_case(brute, ply + 1, player_idx);
    if (value > best) {
      best = value;
    }
  }
  free(moves);
  if (!brute->gave_up) {
    brute_remember(brute, &key, best, BRUTE_BOUND_EXACT);
  }
  return best;
}

// What the player on turn in games[ply] gains when both play as well as they
// can for `depth` plies, and from then on everything goes `favored_player`'s
// way. No search of `depth` plies, whatever it takes the positions at its end
// for, may think that player's prospects better than this.
static Equity brute_depth_value(BruteForce *brute, int ply, int depth,
                                int favored_player) {
  const Game *game = brute->games[ply];
  if (game_over(game)) {
    return 0;
  }
  if (depth == 0) {
    const Equity best_case = brute_best_case(brute, ply, favored_player);
    return game_get_player_on_turn_index(game) == favored_player ? best_case
                                                                 : -best_case;
  }
  BruteKey key = {{0}};
  brute_make_key(brute, game, 2 * depth + favored_player, &key);
  const BruteMemoEntry *entry = brute_find_entry(brute, &key);
  if (entry->generation == brute->memo_generation) {
    return entry->value;
  }
  brute->nodes++;
  if (brute->nodes > brute->node_limit) {
    brute->gave_up = true;
  }
  if (brute->gave_up) {
    return 0;
  }
  int num_moves = 0;
  Move *moves = brute_generate(brute, game, &num_moves);
  Equity best = -BRUTE_INFINITY;
  for (int move_idx = 0; move_idx < num_moves && !brute->gave_up; move_idx++) {
    const Equity gain = brute_play(brute, ply, &moves[move_idx]);
    const Equity value =
        gain - brute_depth_value(brute, ply + 1, depth - 1, favored_player);
    if (value > best) {
      best = value;
    }
  }
  free(moves);
  if (!brute->gave_up) {
    brute_remember(brute, &key, best, BRUTE_BOUND_EXACT);
  }
  return best;
}

// ---------------------------------------------------------------------------
// Positions.
// ---------------------------------------------------------------------------

// Loaded with load_position. As a string so that a failure can be repeated from
// what it prints.
typedef struct RackTestPosition {
  char cgp[RACK_TEST_CGP_SIZE]; // player one's rack first
  int player_on_turn;
  // For the report of a failure, see name_solve: how the solver was asked, NULL
  // if it wasn't, to what depth, and whether plays of the whole rack earned
  // nothing.
  const char *variant_name;
  int plies;
  bool has_no_bonus;
} RackTestPosition;

// How the best play of a position goes, as the brute force finds it.
typedef struct BestLine {
  int num_moves;
  Move moves[BRUTE_MAX_PLIES];
  int num_passes;
  // Passes by a player who had a play, and those of them at the line's end.
  int num_chosen_passes;
  int num_last_chosen_passes;
  int num_one_tile_plays;
  // The longest run of one player's turns that each placed one tile, the
  // opponent's turns between them aside.
  int longest_one_tile_run;
  bool ends_on_passes;
  // Whether a player placed a tile that had no play at the root.
  bool plays_stuck_tile[2];
} BestLine;

typedef struct Solution {
  Equity value;
  BestLine line;
  // Bit ml set for a tile of the player's rack that is in none of its plays at
  // the root, and how many tiles those are.
  uint64_t stuck_tiles[2];
  int num_stuck[2];
} Solution;

// How often something the solver is known to get wrong was checked, how often
// it was wrong, and the first time.
typedef struct KnownFault {
  int checked;
  int wrong;
  RackTestPosition first_position;
  const char *first_what;
  int first_expected;
  int first_actual;
} KnownFault;

// Counts over the positions of one group, for its report.
typedef struct GroupTotals {
  int positions;
  int solves;
  // The games gone through to find the positions.
  int games;
  // Positions, and bounds on the values of every depth, that took the brute
  // force too many nodes.
  int too_big;
  int depths_too_big;
  // Checks of positions it did solve that it had no room left for.
  int unfinished_checks;
  // Plays compared with the wordmap's, and those of RACK_SIZE tiles.
  int compared_plays;
  int compared_whole_racks;
  // Root moves whose own value was asked for.
  int played_moves;
  // Lines played out, which can fall short of their value, and the moves of
  // several ranked.
  KnownFault lines;
  KnownFault ranked_moves;
  // Lists of several moves ranked that were checked for better ones left out.
  int ranked_lists;
  // Positions with a stuck tile, and with one on each side.
  int stuck;
  int stuck_on_both_sides;
  int lines_with_passes;
  int lines_with_chosen_passes;
  int lines_with_one_tile_plays;
  int lines_with_one_tile_runs;
  int longest_one_tile_run;
  int longest_line;
  // Positions in which a player holds RACK_SIZE tiles, those of them in which
  // the other holds a stuck tile, and the longest run in the lines of these.
  int full_racks;
  int full_racks_against_stuck;
  int longest_run_against_stuck;
} GroupTotals;

typedef struct RackTestOptions {
  // Where the games and the deals start.
  uint64_t seed;
  // Multiplies how many positions each group wants.
  int scale;
  // The brute force's nodes for a position, past which it is passed over.
  int node_limit;
  // The players'.
  const char *lexica[2];
} RackTestOptions;

// The kinds of position a group is to find, bit `kind` standing for each, and
// how many of each it has found.
typedef struct KindCounts {
  const char *const *names;
  int num_kinds;
  uint32_t required;
  int wanted;
  int found[MAX_KINDS];
} KindCounts;

typedef struct RackTest {
  RackTestOptions options;
  // NULL when a single position is solved.
  const char *group_name;
  // The kinds the group is looking for, none for some groups.
  KindCounts kinds;
  Config *config;
  // The same but for a bingo bonus of 0.
  Config *no_bonus_config;
  // The same as the first but with wordmaps, or NULL without any.
  Config *wordmap_config;
  Game *game;
  Game *no_bonus_game;
  Game *scratch_game;
  Game *self_play_game;
  Game *drop_game;
  Game *wordmap_game;
  MoveList *best_move_list;
  XoshiroPRNG *prng;
  BruteForce *brute;
  EndgameCtx *endgame_ctx;
  EndgameResults *results;
  TranspositionTable *table;
  TranspositionTable *tiny_table;
  // Not cleared between solves, all of which must be of the same rules.
  TranspositionTable *kept_table;
  // As in RackTestOptions, unless a check needs more.
  int node_limit;
  GroupTotals totals;
  int next_variant;
  // Positions whose best line places a letter past LAST_ENGLISH_LETTER.
  int num_late_letter_lines;
  int num_validated_plays;
  int num_validated_drops;
} RackTest;

static void write_position(const Game *game, RackTestPosition *position) {
  game_get_cgp_string(game, /*write_player_on_turn_first=*/false, position->cgp,
                      sizeof(position->cgp));
  position->player_on_turn = game_get_player_on_turn_index(game);
  position->variant_name = NULL;
  position->plies = 0;
  position->has_no_bonus = false;
}

static bool has_two_lexica(const RackTest *test) {
  return !strings_equal(test->options.lexica[0], test->options.lexica[1]);
}

// The position with how it is solved, for the report of a failure.
static RackTestPosition name_solve(const RackTest *test, const Game *game,
                                   const RackTestPosition *position,
                                   const char *variant_name, int plies) {
  RackTestPosition named_position = *position;
  named_position.variant_name = variant_name;
  named_position.plies = plies;
  named_position.has_no_bonus = game == test->no_bonus_game;
  return named_position;
}

// Loads the position, with the tiles it lacks nowhere rather than in the bag.
static void load_position(Game *game, const RackTestPosition *position) {
  load_cgp_or_die(game, position->cgp);
  Bag *bag = game_get_bag(game);
  while (bag_get_letters(bag) > 0) {
    bag_draw_random_letter(bag, 0);
  }
  game_set_player_on_turn_index(game, position->player_on_turn);
}

// A spec with the position repeats the checks of one position. What earlier
// solves leave behind can matter too, so the group is given as well.
static void report_failed_position(const RackTest *test,
                                   const RackTestPosition *position,
                                   const char *what, int expected, int actual) {
  const RackTestOptions *options = &test->options;
  StringBuilder *lexica = string_builder_create();
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (!strings_equal(options->lexica[player_idx],
                       DEFAULT_RACK_TEST_LEXICON)) {
      string_builder_add_formatted_string(lexica, "l%d=%s,", player_idx + 1,
                                          options->lexica[player_idx]);
    }
  }
  StringBuilder *builder = string_builder_create();
  string_builder_add_formatted_string(builder, "%s: expected %d but got %d (",
                                      what, expected, actual);
  if (position->variant_name == NULL) {
    string_builder_add_string(builder, "no solve");
  } else {
    string_builder_add_formatted_string(
        builder, "%s, %d plies%s", position->variant_name, position->plies,
        position->has_no_bonus ? ", no bonus" : "");
  }
  string_builder_add_formatted_string(
      builder,
      "), RACK_SIZE %d, BOARD_DIM %d. Repeat it with "
      "'endgamerack:%sturn=%d,cgp=%s'",
      RACK_SIZE, BOARD_DIM, string_builder_peek(lexica),
      position->player_on_turn + 1, position->cgp);
  if (test->group_name != NULL) {
    string_builder_add_formatted_string(
        builder,
        ", or if that passes with 'endgamerack:%sgroup=%s,seed=%" PRIu64
        ",scale=%d,nodes=%d'",
        string_builder_peek(lexica), test->group_name, options->seed,
        options->scale, options->node_limit);
  }
  // A failed test aborts, which can lose what stdout still holds.
  (void)fflush(stdout);
  log_fatal("%s", string_builder_peek(builder));
  string_builder_destroy(builder);
  string_builder_destroy(lexica);
}

static uint64_t random_below(RackTest *test, int bound) {
  return prng_get_random_number(test->prng, (uint64_t)bound);
}

// Starts a game in self_play_game, played without the tiles of `held_back`,
// which can be NULL.
static void start_self_play(RackTest *test, uint64_t game_number,
                            const Rack *held_back) {
  Game *game = test->self_play_game;
  game_reset(game);
  game_seed(game, game_number);
  if (held_back != NULL) {
    for (int ml = 0; ml < rack_get_dist_size(held_back); ml++) {
      for (int count = 0; count < rack_get_letter(held_back, ml); count++) {
        const bool drawn =
            bag_draw_letter(game_get_bag(game), (MachineLetter)ml, 0);
        assert(drawn);
      }
    }
  }
  draw_starting_racks(game);
}

// Plays at most `max_moves` moves by static equity in self_play_game, only
// until the bag is empty if stops_at_empty_bag. Returns whether the game goes
// on.
static bool continue_self_play(RackTest *test, int max_moves,
                               bool stops_at_empty_bag) {
  Game *game = test->self_play_game;
  for (int move_idx = 0; move_idx < max_moves && !game_over(game); move_idx++) {
    if (stops_at_empty_bag && bag_is_empty(game_get_bag(game))) {
      return true;
    }
    play_move(get_top_equity_move(game, test->best_move_list), game, NULL);
  }
  return !game_over(game);
}

// Plays a game to where the bag is empty.
static bool self_play_to_endgame(RackTest *test, uint64_t game_number,
                                 const Rack *held_back) {
  start_self_play(test, game_number, held_back);
  return continue_self_play(test, INT32_MAX, /*stops_at_empty_bag=*/true);
}

// Shuffles tiles[0] to tiles[num_tiles - 1].
static void shuffle_tiles(RackTest *test, MachineLetter *tiles, int num_tiles) {
  for (int tile_idx = num_tiles - 1; tile_idx > 0; tile_idx--) {
    const int other_idx = (int)random_below(test, tile_idx + 1);
    const MachineLetter tile = tiles[tile_idx];
    tiles[tile_idx] = tiles[other_idx];
    tiles[other_idx] = tile;
  }
}

static int add_rack_tiles(const Rack *rack, MachineLetter *tiles,
                          int num_tiles) {
  int new_num_tiles = num_tiles;
  for (int ml = 0; ml < rack_get_dist_size(rack); ml++) {
    for (int count = 0; count < rack_get_letter(rack, ml); count++) {
      tiles[new_num_tiles++] = (MachineLetter)ml;
    }
  }
  return new_num_tiles;
}

// The tiles on both racks of `game` and those held back from it, if any, in a
// random order.
static int shuffle_unseen_tiles(RackTest *test, const Game *game,
                                const Rack *held_back, MachineLetter *tiles) {
  int num_tiles = 0;
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    num_tiles = add_rack_tiles(
        player_get_rack(game_get_player(game, player_idx)), tiles, num_tiles);
  }
  if (held_back != NULL) {
    num_tiles = add_rack_tiles(held_back, tiles, num_tiles);
  }
  shuffle_tiles(test, tiles, num_tiles);
  return num_tiles;
}

static void set_rack(const Game *game, int player_idx,
                     const MachineLetter *tiles, int num_tiles) {
  Rack *rack = player_get_rack(game_get_player(game, player_idx));
  rack_reset(rack);
  for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
    rack_add_letter(rack, tiles[tile_idx]);
  }
}

// The position on the board of `board_game` with these racks and any scores,
// which don't matter to the value.
static void make_position(RackTest *test, const Game *board_game, int mover,
                          const MachineLetter *mover_tiles, int num_mover_tiles,
                          const MachineLetter *other_tiles, int num_other_tiles,
                          RackTestPosition *position) {
  Game *game = test->scratch_game;
  game_copy(game, board_game);
  set_rack(game, mover, mover_tiles, num_mover_tiles);
  set_rack(game, 1 - mover, other_tiles, num_other_tiles);
  game_set_player_on_turn_index(game, mover);
  game_set_consecutive_scoreless_turns(game, 0);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    player_set_score(game_get_player(game, player_idx),
                     int_to_equity((int)random_below(test, MAX_DEALT_SCORE)));
  }
  write_position(game, position);
}

static int count_board_blanks(const Game *game) {
  int num_blanks = 0;
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (get_is_blanked(board_get_letter(game_get_board(game), row, col))) {
        num_blanks++;
      }
    }
  }
  return num_blanks;
}

static int count_rack_tiles(const Game *game, int player_idx) {
  return rack_get_total_letters(
      player_get_rack(game_get_player(game, player_idx)));
}

static int count_rack_blanks(const Game *game) {
  int num_blanks = 0;
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    num_blanks +=
        rack_get_letter(player_get_rack(game_get_player(game, player_idx)),
                        BLANK_MACHINE_LETTER);
  }
  return num_blanks;
}

// Bit ml set for each tile a move takes from the rack.
static uint64_t get_placed_tile_types(const Move *move) {
  uint64_t tile_types = 0;
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return tile_types;
  }
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    const MachineLetter ml = move_get_tile(move, tile_idx);
    if (ml != PLAYED_THROUGH_MARKER) {
      tile_types |= UINT64_C(1)
                    << (get_is_blanked(ml) ? BLANK_MACHINE_LETTER : ml);
    }
  }
  return tile_types;
}

// Finds which of a player's tiles are in none of its plays on the board as it
// stands, whoever's turn it is.
static uint64_t find_stuck_tiles(RackTest *test, const Game *game,
                                 int player_idx, int *num_stuck) {
  Game *turn_game = test->scratch_game;
  game_copy(turn_game, game);
  game_set_player_on_turn_index(turn_game, player_idx);
  int num_moves = 0;
  Move *moves = brute_generate(test->brute, turn_game, &num_moves);
  uint64_t playable = 0;
  for (int move_idx = 0; moves != NULL && move_idx < num_moves; move_idx++) {
    playable |= get_placed_tile_types(&moves[move_idx]);
  }
  free(moves);
  const Rack *rack = player_get_rack(game_get_player(game, player_idx));
  uint64_t stuck = 0;
  *num_stuck = 0;
  for (int ml = 0; ml < rack_get_dist_size(rack); ml++) {
    const uint64_t tile_type = UINT64_C(1) << ml;
    if (rack_get_letter(rack, ml) > 0 && (playable & tile_type) == 0) {
      stuck |= tile_type;
      *num_stuck += rack_get_letter(rack, ml);
    }
  }
  return stuck;
}

// Follows the best play from the brute force's root, taking the first of equal
// moves in the order of brute_generate.
static void follow_best_line(RackTest *test, Solution *solution) {
  BruteForce *brute = test->brute;
  BestLine *line = &solution->line;
  memset(line, 0, sizeof(*line));
  int one_tile_run[2] = {0, 0};
  int ply = 0;
  while (!game_over(brute->games[ply]) && !brute->gave_up) {
    const Game *game = brute->games[ply];
    const int mover = game_get_player_on_turn_index(game);
    const Equity value = brute_value(brute, ply);
    int num_moves = 0;
    Move *moves = brute_generate(brute, game, &num_moves);
    if (brute->gave_up) {
      free(moves);
      return;
    }
    int best_idx = 0;
    while (best_idx < num_moves &&
           !brute_move_reaches(brute, ply, &moves[best_idx], value)) {
      best_idx++;
    }
    if (brute->gave_up) {
      free(moves);
      return;
    }
    assert(best_idx < num_moves);
    const Move best_move = moves[best_idx];
    free(moves);
    line->moves[line->num_moves++] = best_move;
    if (move_get_type(&best_move) == GAME_EVENT_PASS) {
      line->num_passes++;
      if (num_moves > 1) {
        line->num_chosen_passes++;
        line->num_last_chosen_passes++;
      } else {
        line->num_last_chosen_passes = 0;
      }
    } else {
      line->num_last_chosen_passes = 0;
    }
    if (move_get_tiles_played(&best_move) == 1) {
      line->num_one_tile_plays++;
      one_tile_run[mover]++;
      if (one_tile_run[mover] > line->longest_one_tile_run) {
        line->longest_one_tile_run = one_tile_run[mover];
      }
    } else {
      one_tile_run[mover] = 0;
    }
    if ((get_placed_tile_types(&best_move) & solution->stuck_tiles[mover]) !=
        0) {
      line->plays_stuck_tile[mover] = true;
    }
    brute_play(brute, ply, &best_move);
    ply++;
  }
  const Game *end = brute->games[ply];
  line->ends_on_passes =
      game_get_game_end_reason(end) == GAME_END_REASON_CONSECUTIVE_ZEROS;
}

// Solves `game` by brute force, leaving it as the brute force's root. Returns
// false when that takes too many nodes.
static bool solve_by_brute_force(RackTest *test, const Game *game,
                                 Solution *solution) {
  memset(solution, 0, sizeof(*solution));
  brute_set_root(test->brute, game, /*two_passes_end=*/true, test->node_limit);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    solution->stuck_tiles[player_idx] = find_stuck_tiles(
        test, game, player_idx, &solution->num_stuck[player_idx]);
  }
  solution->value = brute_value(test->brute, 0);
  follow_best_line(test, solution);
  return !test->brute->gave_up;
}

// The plays listed for either player must be those that the wordmap gives,
// which are found by looking up sets of tiles and not by following the word
// graph.
static void check_plays_with_wordmap(RackTest *test, const Game *game,
                                     const RackTestPosition *position) {
  // The wordmap's game has the bonus.
  if (test->wordmap_game == NULL || game == test->no_bonus_game) {
    return;
  }
  BruteForce *brute = test->brute;
  const bool gave_up = brute->gave_up;
  Game *graph_game = test->scratch_game;
  Game *wordmap_game = test->wordmap_game;
  game_copy(graph_game, game);
  load_position(wordmap_game, position);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    game_set_player_on_turn_index(graph_game, player_idx);
    game_set_player_on_turn_index(wordmap_game, player_idx);
    int num_moves = 0;
    int num_wordmap_moves = 0;
    Move *moves = brute_generate(brute, graph_game, &num_moves);
    Move *wordmap_moves =
        brute_generate(brute, wordmap_game, &num_wordmap_moves);
    if (num_moves != num_wordmap_moves) {
      report_failed_position(test, position, "plays listed without a wordmap",
                             num_wordmap_moves, num_moves);
    }
    for (int move_idx = 0; move_idx < num_moves; move_idx++) {
      if (compare_moves(&moves[move_idx], &wordmap_moves[move_idx],
                        /*allow_duplicates=*/true) != -1) {
        report_failed_position(test, position,
                               "first play not the same with a wordmap",
                               num_moves, move_idx);
      }
      test->totals.compared_whole_racks +=
          move_get_tiles_played(&moves[move_idx]) == RACK_SIZE;
    }
    test->totals.compared_plays += num_moves;
    free(wordmap_moves);
    free(moves);
  }
  brute->gave_up = gave_up;
}

// Counts a position of the group's, solved by brute force, and checks its
// plays.
static void count_position(RackTest *test, const Game *game,
                           const RackTestPosition *position,
                           const Solution *solution) {
  check_plays_with_wordmap(test, game, position);
  GroupTotals *totals = &test->totals;
  const BestLine *line = &solution->line;
  totals->positions++;
  uint64_t placed_tiles = 0;
  for (int move_idx = 0; move_idx < line->num_moves; move_idx++) {
    placed_tiles |= get_placed_tile_types(&line->moves[move_idx]);
  }
  test->num_late_letter_lines +=
      (placed_tiles >> (LAST_ENGLISH_LETTER + 1)) != 0;
  totals->lines_with_passes += line->num_passes > 0;
  totals->lines_with_chosen_passes += line->num_chosen_passes > 0;
  totals->lines_with_one_tile_plays += line->num_one_tile_plays > 0;
  totals->lines_with_one_tile_runs += line->longest_one_tile_run >= 2;
  if (line->longest_one_tile_run > totals->longest_one_tile_run) {
    totals->longest_one_tile_run = line->longest_one_tile_run;
  }
  if (line->num_moves > totals->longest_line) {
    totals->longest_line = line->num_moves;
  }
  totals->stuck += solution->num_stuck[0] + solution->num_stuck[1] > 0;
  totals->stuck_on_both_sides +=
      solution->num_stuck[0] > 0 && solution->num_stuck[1] > 0;
  bool has_full_rack = false;
  bool has_full_rack_against_stuck = false;
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    if (count_rack_tiles(game, player_idx) == RACK_SIZE) {
      has_full_rack = true;
      has_full_rack_against_stuck = has_full_rack_against_stuck ||
                                    solution->num_stuck[1 - player_idx] > 0;
    }
  }
  totals->full_racks += has_full_rack;
  totals->full_racks_against_stuck += has_full_rack_against_stuck;
  if (has_full_rack_against_stuck &&
      line->longest_one_tile_run > totals->longest_run_against_stuck) {
    totals->longest_run_against_stuck = line->longest_one_tile_run;
  }
}

// Notes one check of something the solver can get wrong, and whether it did.
static void count_known_fault(KnownFault *fault,
                              const RackTestPosition *position,
                              const char *what, int expected, int actual) {
  fault->checked++;
  if (expected == actual) {
    return;
  }
  if (fault->wrong == 0) {
    fault->first_position = *position;
    fault->first_what = what;
    fault->first_expected = expected;
    fault->first_actual = actual;
  }
  fault->wrong++;
}

// Fails with the first of them if more were wrong than `spare` and one in
// `rarity`.
static void check_known_fault(const RackTest *test, const KnownFault *fault,
                              const char *name, int spare, int rarity) {
  const int allowed = spare + fault->checked / rarity;
  if (fault->wrong > allowed) {
    printf("endgamerack: %d of %d %s were wrong, more than the %d allowed; the "
           "first is:\n",
           fault->wrong, fault->checked, name, allowed);
    report_failed_position(test, &fault->first_position, fault->first_what,
                           fault->first_expected, fault->first_actual);
  }
}

// Prints the group's counts, of which a full rack must be in at least
// `min_full_racks` positions.
static void report_group(RackTest *test, const char *name, int min_full_racks) {
  const GroupTotals *totals = &test->totals;
  printf("endgamerack %s: %d positions, %d solves; best lines with "
         "a pass %d (chosen %d), a one-tile play %d, one-tile turns in a row "
         "%d (up to %d); longest line %d\n",
         name, totals->positions, totals->solves, totals->lines_with_passes,
         totals->lines_with_chosen_passes, totals->lines_with_one_tile_plays,
         totals->lines_with_one_tile_runs, totals->longest_one_tile_run,
         totals->longest_line);
  printf("endgamerack %s: a stuck tile in %d positions, on both sides in %d\n",
         name, totals->stuck, totals->stuck_on_both_sides);
  printf(
      "endgamerack %s: a rack of %d in %d positions, against a stuck tile in "
      "%d, with up to %d one-tile turns in a row\n",
      name, RACK_SIZE, totals->full_racks, totals->full_racks_against_stuck,
      totals->longest_run_against_stuck);
  printf("endgamerack %s: %d lines played out, %d fell short of their value; "
         "%d moves of several ranked, %d misvalued, in %d lists with no better "
         "move left out; %d played moves valued\n",
         name, totals->lines.checked, totals->lines.wrong,
         totals->ranked_moves.checked, totals->ranked_moves.wrong,
         totals->ranked_lists, totals->played_moves);
  printf("endgamerack %s: %d plays the same with a wordmap, %d of them of %d "
         "tiles\n",
         name, totals->compared_plays, totals->compared_whole_racks, RACK_SIZE);
  printf("endgamerack %s: %d games; too big for the brute force: %d positions, "
         "%d bounds of every depth, %d other checks\n",
         name, totals->games, totals->too_big, totals->depths_too_big,
         totals->unfinished_checks);
  assert(totals->full_racks >= min_full_racks);
  assert(totals->unfinished_checks <=
         UNFINISHED_CHECKS_SPARE + totals->positions / UNFINISHED_CHECK_RARITY);
  check_known_fault(test, &totals->lines, "lines", WRONG_LINES_SPARE,
                    WRONG_LINE_RARITY);
  check_known_fault(test, &totals->ranked_moves, "ranked moves",
                    WRONG_RANKS_SPARE, WRONG_RANK_RARITY);
  memset(&test->totals, 0, sizeof(test->totals));
  memset(&test->kinds, 0, sizeof(test->kinds));
}

static void count_kinds(KindCounts *counts, uint32_t kinds) {
  for (int kind = 0; kind < counts->num_kinds; kind++) {
    counts->found[kind] += (kinds & (UINT32_C(1) << kind)) != 0;
  }
}

// Whether there are too few yet of any of `kinds`.
static bool needs_kinds(const KindCounts *counts, uint32_t kinds) {
  for (int kind = 0; kind < counts->num_kinds; kind++) {
    if ((kinds & (UINT32_C(1) << kind)) != 0 &&
        counts->found[kind] < counts->wanted) {
      return true;
    }
  }
  return false;
}

// Every kind up to num_kinds.
static uint32_t all_kinds(int num_kinds) {
  return (UINT32_C(1) << num_kinds) - 1;
}

static void report_kinds(const char *group, const KindCounts *counts) {
  for (int kind = 0; kind < counts->num_kinds; kind++) {
    printf("endgamerack %s: %d with %s\n", group, counts->found[kind],
           counts->names[kind]);
  }
}

// Goes on to the next game of a group that looks for positions until it has
// enough. Fails, saying what is still wanted, when that takes so many games
// that it would go on for ever.
static void take_next_game(RackTest *test, uint64_t *game_number) {
  (*game_number)++;
  test->totals.games++;
  if (test->totals.games <= MAX_GAMES_TRIED * test->options.scale) {
    return;
  }
  StringBuilder *builder = string_builder_create();
  string_builder_add_formatted_string(
      builder,
      "endgamerack %s: too few positions in %d games: %d in all, and %d too "
      "big for the brute force",
      test->group_name, test->totals.games - 1, test->totals.positions,
      test->totals.too_big);
  const KindCounts *kinds = &test->kinds;
  for (int kind = 0; kind < kinds->num_kinds; kind++) {
    if (needs_kinds(kinds, kinds->required & (UINT32_C(1) << kind))) {
      string_builder_add_formatted_string(
          builder, "; %d of the %d wanted with %s", kinds->found[kind],
          kinds->wanted, kinds->names[kind]);
    }
  }
  (void)fflush(stdout);
  log_fatal("%s, with RACK_SIZE %d, BOARD_DIM %d, seed %" PRIu64,
            string_builder_peek(builder), RACK_SIZE, BOARD_DIM,
            test->options.seed);
  string_builder_destroy(builder);
}

// ---------------------------------------------------------------------------
// The solver under test.
// ---------------------------------------------------------------------------

typedef enum {
  SOLVER_VARIANT_DEFAULT,
  SOLVER_VARIANT_THREADS,
  SOLVER_VARIANT_TINY_TABLE,
  SOLVER_VARIANT_NO_TABLE,
  SOLVER_VARIANT_INLINE,
  SOLVER_VARIANT_MULTI_PV,
  SOLVER_VARIANT_NO_HEURISTICS,
  SOLVER_VARIANT_NO_PASS_BYPASS,
  SOLVER_VARIANT_NO_INCREMENTAL_MOVEGEN,
  SOLVER_VARIANT_NO_SHORTCUTS,
  SOLVER_VARIANT_STATIC_PLAYOUTS,
  SOLVER_VARIANT_NO_PRUNING,
  SOLVER_VARIANT_KEPT_TABLE,
  NUM_SOLVER_VARIANTS,
} solver_variant_t;

static const char *const SOLVER_VARIANT_NAMES[NUM_SOLVER_VARIANTS] = {
    "default solve",
    "three threads",
    "tiny table",
    "no table",
    "inline solve",
    "ranked moves",
    "no heuristics",
    "no forced-pass bypass",
    "no incremental move lists",
    "no best-reply shortcuts",
    "static playouts",
    "no word pruning",
    "a table kept from other solves",
};

// The arguments of the endgame command, but for the variant's difference.
static void fill_solver_args(RackTest *test, const Game *game, int plies,
                             solver_variant_t variant, EndgameArgs *args) {
  TranspositionTable *table = test->table;
  if (variant == SOLVER_VARIANT_TINY_TABLE) {
    table = test->tiny_table;
  } else if (variant == SOLVER_VARIANT_NO_TABLE) {
    table = NULL;
  } else if (variant == SOLVER_VARIANT_KEPT_TABLE && game == test->game) {
    table = test->kept_table;
  }
  if (table != NULL && table != test->kept_table) {
    transposition_table_reset(table);
  }
  endgame_args_fill(
      config_get_thread_control(test->config), game, /*tt_fraction_of_mem=*/0,
      plies, RACK_TEST_SMALL_MOVE_ARENA,
      variant == SOLVER_VARIANT_THREADS ? RACK_TEST_THREADS : 1,
      /*use_heuristics=*/variant != SOLVER_VARIANT_NO_HEURISTICS,
      variant == SOLVER_VARIANT_MULTI_PV ? RACK_TEST_RANKED_MOVES : 1,
      /*per_ply_callback=*/NULL, /*per_ply_callback_data=*/NULL,
      /*before_search_callback=*/NULL, /*before_search_callback_data=*/NULL,
      /*per_root_move_callback=*/NULL, /*per_root_move_callback_data=*/NULL,
      // Which of the two is no matter when the players share a lexicon.
      DUAL_LEXICON_MODE_INFORMED,
      /*forced_pass_bypass=*/variant != SOLVER_VARIANT_NO_PASS_BYPASS,
      /*incremental_movegen=*/variant != SOLVER_VARIANT_NO_INCREMENTAL_MOVEGEN,
      /*disable_best_reply_shortcuts=*/variant == SOLVER_VARIANT_NO_SHORTCUTS,
      /*enable_pv_display=*/true, /*soft_time_limit=*/0, /*hard_time_limit=*/0,
      /*seed=*/1, /*skip_word_pruning=*/variant == SOLVER_VARIANT_NO_PRUNING,
      table, /*max_workers=*/0, /*first_win=*/false,
      /*first_win_fallback_moves=*/0, /*use_initial_window=*/false,
      /*initial_alpha=*/0, /*initial_beta=*/0, /*external_deadline_ns=*/0,
      /*actual_move=*/NULL, args);
  args->static_leaf_playouts = variant == SOLVER_VARIANT_STATIC_PLAYOUTS;
}

static void run_solver(RackTest *test, const EndgameArgs *args) {
  ErrorStack *error_stack = error_stack_create();
  endgame_solve(&test->endgame_ctx, args, test->results, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    error_stack_print_and_reset(error_stack);
    assert(0);
  }
  error_stack_destroy(error_stack);
  test->totals.solves++;
}

// The squares a move puts tiles on, as row * BOARD_DIM + col, with the tiles.
static int get_placements(const Move *move, int *squares,
                          MachineLetter *tiles) {
  int num_placed = 0;
  if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return num_placed;
  }
  const bool vertical = board_is_dir_vertical(move_get_dir(move));
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    const MachineLetter ml = move_get_tile(move, tile_idx);
    if (ml == PLAYED_THROUGH_MARKER) {
      continue;
    }
    const int row = move_get_row_start(move) + (vertical ? tile_idx : 0);
    const int col = move_get_col_start(move) + (vertical ? 0 : tile_idx);
    assert(num_placed < RACK_SIZE);
    squares[num_placed] = row * BOARD_DIM + col;
    tiles[num_placed] = ml;
    num_placed++;
  }
  return num_placed;
}

// Whether two moves put the same tiles on the same squares for the same score.
// One tile that makes two words can be written in either direction.
static bool moves_have_same_effect(const Move *left, const Move *right) {
  int left_squares[RACK_SIZE];
  int right_squares[RACK_SIZE];
  MachineLetter left_tiles[RACK_SIZE];
  MachineLetter right_tiles[RACK_SIZE];
  const int num_placed = get_placements(left, left_squares, left_tiles);
  if (move_get_type(left) != move_get_type(right) ||
      move_get_score(left) != move_get_score(right) ||
      move_get_tiles_played(left) != move_get_tiles_played(right) ||
      num_placed != get_placements(right, right_squares, right_tiles)) {
    return false;
  }
  for (int tile_idx = 0; tile_idx < num_placed; tile_idx++) {
    if (left_squares[tile_idx] != right_squares[tile_idx] ||
        left_tiles[tile_idx] != right_tiles[tile_idx]) {
      return false;
    }
  }
  return true;
}

// Plays the first `num_moves` moves of a line from the root of the brute force,
// each of which must be one of the generator's plays with the generator's
// score. Returns false if the brute force ran out of room.
static bool play_line_moves(RackTest *test, const RackTestPosition *position,
                            const PVLine *pv_line, int num_moves) {
  BruteForce *brute = test->brute;
  for (int ply = 0; ply < num_moves; ply++) {
    const Game *game = brute->games[ply];
    if (game_over(game)) {
      report_failed_position(test, position,
                             "moves in a line past the game's end", ply,
                             num_moves);
    }
    Move line_move;
    small_move_to_move(&line_move, &pv_line->moves[ply], game_get_board(game));
    int num_legal_moves = 0;
    Move *legal_moves = brute_generate(brute, game, &num_legal_moves);
    if (legal_moves == NULL) {
      return false;
    }
    bool is_legal = false;
    for (int move_idx = 0; move_idx < num_legal_moves; move_idx++) {
      // A one-tile play that makes two words has two notations.
      is_legal = is_legal ||
                 moves_have_same_effect(&legal_moves[move_idx], &line_move);
    }
    free(legal_moves);
    if (!is_legal) {
      report_failed_position(test, position, "illegal move in the line at ply",
                             ply, ply);
    }
    brute_play(brute, ply, &line_move);
  }
  return true;
}

// Plays the first `num_moves` moves of a line with play_line_moves. Returns
// what the player on turn at the root has gained by the end of the game, with
// the brute force playing any part the line leaves out.
static Equity play_out_line(RackTest *test, const RackTestPosition *position,
                            const PVLine *pv_line, int num_moves) {
  BruteForce *brute = test->brute;
  const int root_mover = game_get_player_on_turn_index(brute->games[0]);
  if (!play_line_moves(test, position, pv_line, num_moves)) {
    return 0;
  }
  Equity rest = 0;
  if (!game_over(brute->games[num_moves])) {
    rest = brute_value(brute, num_moves);
    if (game_get_player_on_turn_index(brute->games[num_moves]) != root_mover) {
      rest = -rest;
    }
  }
  return spread_of(brute->games[num_moves], root_mover) -
         spread_of(brute->games[0], root_mover) + rest;
}

// Prints a line of the solver's from the brute force's root, with what the
// position is worth to the player on turn at the root after each move.
static void print_solver_line(RackTest *test, const RackTestPosition *position,
                              const PVLine *pv_line) {
  StringBuilder *builder = string_builder_create();
  for (int ply = 0; ply < pv_line->num_moves; ply++) {
    const Equity value = play_out_line(test, position, pv_line, ply + 1);
    const Board *board = game_get_board(test->brute->games[ply]);
    Move move;
    small_move_to_move(&move, &pv_line->moves[ply], board);
    string_builder_add_string(builder,
                              ply == pv_line->negamax_depth ? " | " : "  ");
    string_builder_add_move(builder, board, &move, game_get_ld(test->game),
                            true);
    string_builder_add_formatted_string(builder, " [%d]", equity_to_int(value));
  }
  printf("The line, | where its proven part ends:%s\n",
         string_builder_peek(builder));
  string_builder_destroy(builder);
}

// Plays out the first `num_moves` moves of a line, which must be worth
// `expected`. Where the solver is known to get that wrong, `fault` counts how
// often it does, and is NULL elsewhere. Returns false if the brute force ran
// out of room to say.
static bool check_line_value(RackTest *test, const RackTestPosition *position,
                             const char *what, const PVLine *pv_line,
                             int num_moves, Equity expected,
                             KnownFault *fault) {
  const Equity value = play_out_line(test, position, pv_line, num_moves);
  if (test->brute->gave_up) {
    test->totals.unfinished_checks++;
    return false;
  }
  if (fault != NULL) {
    count_known_fault(fault, position, what, equity_to_int(expected),
                      equity_to_int(value));
  }
  if (value != expected && (fault == NULL || test->group_name == NULL)) {
    print_solver_line(test, position, pv_line);
  }
  if (value != expected && fault == NULL) {
    report_failed_position(test, position, what, equity_to_int(expected),
                           equity_to_int(value));
  }
  return true;
}

// check_line_value for a line and not only its first move.
static bool check_whole_line_value(RackTest *test,
                                   const RackTestPosition *position,
                                   const char *what, const PVLine *pv_line,
                                   int num_moves, Equity expected) {
  return check_line_value(test, position, what, pv_line, num_moves, expected,
                          num_moves > 1 && SOLVER_CAN_GIVE_WRONG_LINES
                              ? &test->totals.lines
                              : NULL);
}

// Checks that the moves ranked in the solver's results are the best there are
// from the brute force's root: as many as were asked for or as there are, each
// of them once, in order, and no better move left out. That each is worth what
// it is shown with is check_line_value's to check. A player with one tile is
// left out, as of its plays the solver lists only the best.
static void check_ranked_list(RackTest *test, const RackTestPosition *position,
                              KnownFault *fault) {
  BruteForce *brute = test->brute;
  const Game *root = brute->games[0];
  if (count_rack_tiles(root, game_get_player_on_turn_index(root)) == 1) {
    return;
  }
  const int num_ranked = endgame_results_get_num_pvs(test->results);
  int num_moves = 0;
  Move *moves = brute_generate(brute, root, &num_moves);
  if (moves == NULL) {
    test->totals.unfinished_checks++;
    return;
  }
  const int num_wanted =
      num_moves < RACK_TEST_RANKED_MOVES ? num_moves : RACK_TEST_RANKED_MOVES;
  if (num_ranked != num_wanted) {
    report_failed_position(test, position, "moves ranked", num_wanted,
                           num_ranked);
  }
  const PVLine *last_line =
      endgame_results_get_multi_pvline(test->results, num_ranked - 1);
  int num_ranked_above_last = 0;
  for (int rank = 0; rank < num_ranked; rank++) {
    const PVLine *line = endgame_results_get_multi_pvline(test->results, rank);
    num_ranked_above_last += line->score > last_line->score;
    for (int higher_rank = 0; higher_rank < rank; higher_rank++) {
      const PVLine *higher_line =
          endgame_results_get_multi_pvline(test->results, higher_rank);
      if (higher_line->moves[0].tiny_move == line->moves[0].tiny_move) {
        report_failed_position(test, position, "rank of a move ranked twice",
                               higher_rank, rank);
      }
      if (higher_line->score < line->score) {
        report_failed_position(test, position, "least score ranked higher",
                               line->score, higher_line->score);
      }
    }
  }
  const Equity above_last = int_to_equity(last_line->score) + 1;
  int num_above_last = 0;
  for (int move_idx = 0; move_idx < num_moves && !brute->gave_up; move_idx++) {
    num_above_last +=
        brute_move_reaches(brute, 0, &moves[move_idx], above_last);
  }
  free(moves);
  if (brute->gave_up) {
    test->totals.unfinished_checks++;
    return;
  }
  test->totals.ranked_lists++;
  if (fault != NULL) {
    count_known_fault(fault, position, "moves better than the last one ranked",
                      num_above_last, num_ranked_above_last);
  } else if (num_above_last != num_ranked_above_last) {
    report_failed_position(test, position,
                           "moves better than the last one ranked",
                           num_above_last, num_ranked_above_last);
  }
}

// Solves the position with the solver and checks the value it finds, its best
// move and its line against the brute force, whose root the position must be.
static void check_solver(RackTest *test, const Game *game,
                         const RackTestPosition *solved_position,
                         const Solution *solution, int plies,
                         solver_variant_t variant) {
  const RackTestPosition named_position = name_solve(
      test, game, solved_position, SOLVER_VARIANT_NAMES[variant], plies);
  const RackTestPosition *position = &named_position;
  EndgameArgs args;
  fill_solver_args(test, game, plies, variant, &args);
  if (variant == SOLVER_VARIANT_INLINE) {
    endgame_solve_inline(&test->endgame_ctx, &args, test->results);
    test->totals.solves++;
  } else {
    run_solver(test, &args);
  }
  const int expected = equity_to_int(solution->value);
  const PVLine *best_line =
      endgame_results_get_pvline(test->results, ENDGAME_RESULT_BEST);
  if (best_line->score != expected) {
    report_failed_position(test, position, "value", expected, best_line->score);
  }
  if (best_line->num_moves < 1) {
    report_failed_position(test, position, "moves in the best line", 1, 0);
  }
  // The brute force has the position's values from when it solved it, so what
  // it is asked here costs little, unless the solver's moves are bad ones.
  test->brute->node_limit = BRUTE_NODE_ROOM;
  // The first move alone, then the part of the line that the search proved.
  if (!check_line_value(test, position, "best move's value", best_line, 1,
                        solution->value, NULL) ||
      !check_whole_line_value(test, position, "best line's value", best_line,
                              best_line->negamax_depth, solution->value)) {
    return;
  }
  if (variant == SOLVER_VARIANT_INLINE || variant == SOLVER_VARIANT_NO_TABLE) {
    return; // neither completes a line for display
  }
  // The lines for display go on to the end of the game.
  const int num_ranked = endgame_results_get_num_pvs(test->results);
  assert(num_ranked >= 1);
  KnownFault *ranking_fault = num_ranked > 1 && SOLVER_CAN_MISVALUE_RANKED_MOVES
                                  ? &test->totals.ranked_moves
                                  : NULL;
  const int num_misvalued_before = test->totals.ranked_moves.wrong;
  bool shows_best_value = false;
  for (int rank = 0; rank < num_ranked; rank++) {
    const PVLine *ranked_line =
        endgame_results_get_multi_pvline(test->results, rank);
    shows_best_value = shows_best_value || ranked_line->score == expected;
    if (rank == 0 && ranked_line->score != expected &&
        (ranking_fault == NULL || ranked_line->score < expected)) {
      report_failed_position(test, position, "displayed score", expected,
                             ranked_line->score);
    }
    const Equity ranked_value = int_to_equity(ranked_line->score);
    if (!check_whole_line_value(test, position, "displayed line's value",
                                ranked_line, ranked_line->num_moves,
                                ranked_value)) {
      return;
    }
    if (!game_over(test->brute->games[ranked_line->num_moves])) {
      report_failed_position(
          test, position, "moves in a line that ends the game",
          ranked_line->num_moves + 1, ranked_line->num_moves);
    }
    if (!check_line_value(test, position, "displayed move's value", ranked_line,
                          1, ranked_value, ranking_fault)) {
      return;
    }
  }
  if (!shows_best_value) {
    report_failed_position(test, position, "ranked moves with the best value",
                           1, 0);
  }
  // A move with a wrong value, which is counted, can push a better one out.
  if (variant == SOLVER_VARIANT_MULTI_PV &&
      test->totals.ranked_moves.wrong == num_misvalued_before) {
    check_ranked_list(test, position, ranking_fault);
  }
}

// Checks the solver on the position loaded in test->game with the arguments of
// the next variant in turn.
static void check_next_variant(RackTest *test, const RackTestPosition *position,
                               const Solution *solution) {
  test->next_variant = test->next_variant % (NUM_SOLVER_VARIANTS - 1) + 1;
  check_solver(test, test->game, position, solution, MAX_SEARCH_DEPTH,
               (solver_variant_t)test->next_variant);
}

// Solves a position that a group has found by brute force, loaded in
// test->game. Returns false, counting it as passed over, when that takes too
// many nodes.
static bool solve_found_position(RackTest *test,
                                 const RackTestPosition *position,
                                 Solution *solution) {
  load_position(test->game, position);
  const bool finished = solve_by_brute_force(test, test->game, solution);
  test->totals.too_big += !finished;
  return finished;
}

// Solves the position by brute force and then, if that finishes, with the
// solver's default arguments and with those of one other variant, each position
// taking the next one. Returns whether the brute force finished.
static bool solve_and_check(RackTest *test, const RackTestPosition *position,
                            Solution *solution) {
  if (!solve_found_position(test, position, solution)) {
    return false;
  }
  count_position(test, test->game, position, solution);
  check_solver(test, test->game, position, solution, MAX_SEARCH_DEPTH,
               SOLVER_VARIANT_DEFAULT);
  check_next_variant(test, position, solution);
  return true;
}

// The value a solve gives a move that was played, which it is asked for beside
// the best, for a few of the plays from the brute force's root.
static void check_played_moves(RackTest *test, const Game *game,
                               const RackTestPosition *solved_position,
                               const Solution *solution) {
  const RackTestPosition position = name_solve(
      test, game, solved_position, "a played move's value", MAX_SEARCH_DEPTH);
  BruteForce *brute = test->brute;
  brute_set_root(brute, game, /*two_passes_end=*/true, BRUTE_NODE_ROOM);
  int num_moves = 0;
  Move *moves = brute_generate(brute, brute->games[0], &num_moves);
  for (int check_idx = 0; moves != NULL && check_idx < PLAYED_MOVES_CHECKED;
       check_idx++) {
    const Move *move = &moves[random_below(test, num_moves)];
    const Equity gain = brute_play(brute, 0, move);
    const Equity value = gain - brute_value(brute, 1);
    if (brute->gave_up) {
      test->totals.unfinished_checks++;
      break;
    }
    EndgameArgs args;
    fill_solver_args(test, game, MAX_SEARCH_DEPTH, SOLVER_VARIANT_DEFAULT,
                     &args);
    args.actual_move = move;
    run_solver(test, &args);
    if (!endgame_results_get_actual_move_found(test->results)) {
      report_failed_position(test, &position, "played moves found", 1, 0);
    }
    const int solver_value =
        endgame_results_get_pvline(test->results, ENDGAME_RESULT_ACTUAL)->score;
    if (solver_value != equity_to_int(value)) {
      report_failed_position(test, &position, "value of a played move",
                             equity_to_int(value), solver_value);
    }
    const int best_value =
        endgame_results_get_pvline(test->results, ENDGAME_RESULT_BEST)->score;
    if (best_value != equity_to_int(solution->value)) {
      report_failed_position(test, &position, "value beside a played move's",
                             equity_to_int(solution->value), best_value);
    }
    test->totals.played_moves++;
  }
  free(moves);
}

static int solve_to_depth(RackTest *test, const Game *game, int depth,
                          solver_variant_t variant) {
  EndgameArgs args;
  fill_solver_args(test, game, depth, variant, &args);
  run_solver(test, &args);
  return endgame_results_get_pvline(test->results, ENDGAME_RESULT_BEST)->score;
}

// The incremental move lists must not change what a solve of any depth finds,
// right or not: what they get wrong can change only guesses, which an
// exhaustive search has none of.
static void check_incremental_depths(RackTest *test, const Game *game,
                                     const RackTestPosition *solved_position,
                                     int max_depth) {
  for (int depth = 1; depth <= max_depth; depth++) {
    const int value = solve_to_depth(test, game, depth, SOLVER_VARIANT_DEFAULT);
    const int scratch_value = solve_to_depth(
        test, game, depth, SOLVER_VARIANT_NO_INCREMENTAL_MOVEGEN);
    if (value != scratch_value) {
      const RackTestPosition position =
          name_solve(test, game, solved_position,
                     SOLVER_VARIANT_NAMES[SOLVER_VARIANT_DEFAULT], depth);
      report_failed_position(test, &position,
                             "value with incremental move lists", scratch_value,
                             value);
    }
  }
}

// The lines a solve reports after each depth, for the moves it then ranks
// highest.
typedef struct ReportedLines {
  int num_lines;
  PVLine lines[MAX_REPORTED_LINES];
} ReportedLines;

static void record_reported_lines(int depth __attribute__((unused)),
                                  int32_t value __attribute__((unused)),
                                  const PVLine *pv_line __attribute__((unused)),
                                  const Game *game __attribute__((unused)),
                                  const PVLine *ranked_pvs, int num_ranked_pvs,
                                  void *user_data) {
  ReportedLines *reported = (ReportedLines *)user_data;
  for (int rank = 0;
       rank < num_ranked_pvs && reported->num_lines < MAX_REPORTED_LINES;
       rank++) {
    reported->lines[reported->num_lines++] = ranked_pvs[rank];
  }
}

// Every move of the lines a solve reports on its way must be a legal play. Past
// their first moves the lines come from the transposition table, so this checks
// the plays stored there, which otherwise only order the moves.
static void check_reported_lines(RackTest *test, const Game *game,
                                 const RackTestPosition *solved_position) {
  const RackTestPosition position = name_solve(
      test, game, solved_position, "lines after each depth", MAX_SEARCH_DEPTH);
  ReportedLines *reported = calloc_or_die(1, sizeof(ReportedLines));
  EndgameArgs args;
  fill_solver_args(test, game, MAX_SEARCH_DEPTH, SOLVER_VARIANT_DEFAULT, &args);
  args.per_ply_callback = record_reported_lines;
  args.per_ply_callback_data = reported;
  run_solver(test, &args);
  assert(reported->num_lines > 0);
  brute_set_root(test->brute, game, /*two_passes_end=*/true, BRUTE_NODE_ROOM);
  for (int line_idx = 0; line_idx < reported->num_lines; line_idx++) {
    const PVLine *line = &reported->lines[line_idx];
    if (!play_line_moves(test, &position, line, line->num_moves)) {
      test->totals.unfinished_checks++;
      break;
    }
  }
  free(reported);
}

// ---------------------------------------------------------------------------
// The brute force itself.
// ---------------------------------------------------------------------------

static bool brute_finds_play(const Move *moves, int num_moves,
                             const Move *wanted) {
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    if (moves_have_same_effect(&moves[move_idx], wanted)) {
      return true;
    }
  }
  return false;
}

// Whether validated_moves, which shares nothing with move generation, takes a
// move of the player on turn, with *score set to the score it gives.
static bool validate_move(const Game *game, const Move *move, Equity *score) {
  StringBuilder *move_builder = string_builder_create();
  string_builder_add_ucgi_move(move_builder, move, game_get_board(game),
                               game_get_ld(game));
  ErrorStack *error_stack = error_stack_create();
  ValidatedMoves *validated = validated_moves_create(
      game, game_get_player_on_turn_index(game),
      string_builder_peek(move_builder), /*allow_phonies=*/false,
      /*allow_playthrough=*/false, error_stack);
  const bool is_valid = error_stack_is_empty(error_stack);
  if (is_valid) {
    assert(validated_moves_get_number_of_moves(validated) == 1);
    *score = move_get_score(validated_moves_get_move(validated, 0));
  }
  validated_moves_destroy(validated);
  error_stack_destroy(error_stack);
  string_builder_destroy(move_builder);
  return is_valid;
}

// Drops one tile on an empty square, written along `dir`, with the tiles on the
// board on either side of it.
static void make_one_tile_move(const Board *board, int row, int col, int dir,
                               MachineLetter tile, Move *move) {
  const int row_step = board_is_dir_vertical(dir) ? 1 : 0;
  const int col_step = 1 - row_step;
  int before = 0;
  while (board_is_position_in_bounds(row - (before + 1) * row_step,
                                     col - (before + 1) * col_step) &&
         board_get_letter(board, row - (before + 1) * row_step,
                          col - (before + 1) * col_step) !=
             ALPHABET_EMPTY_SQUARE_MARKER) {
    before++;
  }
  int after = 0;
  while (board_is_position_in_bounds(row + (after + 1) * row_step,
                                     col + (after + 1) * col_step) &&
         board_get_letter(board, row + (after + 1) * row_step,
                          col + (after + 1) * col_step) !=
             ALPHABET_EMPTY_SQUARE_MARKER) {
    after++;
  }
  MachineLetter strip[BOARD_DIM] = {0};
  for (int tile_idx = 0; tile_idx <= before + after; tile_idx++) {
    strip[tile_idx] = tile_idx == before ? tile : PLAYED_THROUGH_MARKER;
  }
  move_set_all(move, strip, 0, before + after, /*score=*/0,
               row - before * row_step, col - before * col_step,
               /*tiles_played=*/1, dir, GAME_EVENT_TILE_PLACEMENT_MOVE,
               /*leave_value=*/0);
}

// Checks the generator, on which the brute force rests, by validated_moves:
// that every play it lists is legal and scores what it says, and that it lists
// every one-tile play there is, by trying each tile on each square. What a
// stuck tile can do depends on the second.
static void check_generated_plays(RackTest *test, const Game *game,
                                  const RackTestPosition *position) {
  const Board *board = game_get_board(game);
  int num_moves = 0;
  Move *moves = brute_generate(test->brute, game, &num_moves);
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    const Move *move = &moves[move_idx];
    if (move_get_type(move) == GAME_EVENT_PASS) {
      continue;
    }
    Equity score = 0;
    if (!validate_move(game, move, &score) || score != move_get_score(move)) {
      report_failed_position(test, position, "score of a generated play",
                             equity_to_int(score),
                             equity_to_int(move_get_score(move)));
    }
    test->num_validated_plays++;
  }
  const Rack *rack = player_get_rack(
      game_get_player(game, game_get_player_on_turn_index(game)));
  const int num_letters = rack_get_dist_size(rack);
  for (int square = 0; square < BOARD_DIM * BOARD_DIM; square++) {
    const int row = square / BOARD_DIM;
    const int col = square % BOARD_DIM;
    if (board_get_letter(board, row, col) != ALPHABET_EMPTY_SQUARE_MARKER ||
        board_are_all_adjacent_squares_empty(board, row, col)) {
      continue;
    }
    for (int letter = 1; letter < num_letters; letter++) {
      for (int is_blank = 0; is_blank < 2; is_blank++) {
        if (rack_get_letter(rack, is_blank ? BLANK_MACHINE_LETTER
                                           : (MachineLetter)letter) == 0) {
          continue;
        }
        const MachineLetter tile =
            is_blank ? get_blanked_machine_letter((MachineLetter)letter)
                     : (MachineLetter)letter;
        Move drop;
        make_one_tile_move(board, row, col, BOARD_HORIZONTAL_DIRECTION, tile,
                           &drop);
        if (move_get_tiles_length(&drop) == 1) {
          make_one_tile_move(board, row, col, BOARD_VERTICAL_DIRECTION, tile,
                             &drop);
        }
        Equity score = 0;
        if (!validate_move(game, &drop, &score)) {
          continue;
        }
        move_set_score(&drop, score);
        if (!brute_finds_play(moves, num_moves, &drop)) {
          report_failed_position(
              test, position, "one-tile play missed on square", square, letter);
        }
        test->num_validated_drops++;
      }
    }
  }
  free(moves);
}

// ---------------------------------------------------------------------------
// Full racks and even small ones.
// ---------------------------------------------------------------------------

typedef struct RackShape {
  int mover_tiles;
  int other_tiles;
} RackShape;

typedef enum {
  SHAPE_PLAYER_ONE_ON_TURN,
  SHAPE_PLAYER_TWO_ON_TURN,
  SHAPE_BLANK_IN_HAND,
  SHAPE_BLANK_ON_BOARD,
  NUM_SHAPE_KINDS,
} shape_kind_t;

static const char *const SHAPE_KIND_NAMES[NUM_SHAPE_KINDS] = {
    "player one on turn",
    "player two on turn",
    "a blank in hand",
    "a blank on the board",
};

static uint32_t classify_shape_position(const Game *game) {
  uint32_t kinds = UINT32_C(1) << (game_get_player_on_turn_index(game) == 0
                                       ? SHAPE_PLAYER_ONE_ON_TURN
                                       : SHAPE_PLAYER_TWO_ON_TURN);
  if (count_rack_blanks(game) > 0) {
    kinds |= UINT32_C(1) << SHAPE_BLANK_IN_HAND;
  }
  if (count_board_blanks(game) > 0) {
    kinds |= UINT32_C(1) << SHAPE_BLANK_ON_BOARD;
  }
  return kinds;
}

// Deals the shape from the game with this number, played without the tiles of
// `held_back`, which can be NULL and otherwise go to the players first.
// Returns whether the brute force could solve what came of it, and then the
// kinds of position it is.
static bool try_rack_shape(RackTest *test, uint64_t game_number,
                           const RackShape *shape, const Rack *held_back,
                           uint32_t *kinds) {
  if (!self_play_to_endgame(test, game_number, held_back)) {
    return false;
  }
  MachineLetter tiles[MAX_UNSEEN_TILES];
  int num_tiles = 0;
  if (held_back != NULL) {
    num_tiles = add_rack_tiles(held_back, tiles, num_tiles);
  }
  num_tiles +=
      shuffle_unseen_tiles(test, test->self_play_game, NULL, tiles + num_tiles);
  if (num_tiles < shape->mover_tiles + shape->other_tiles) {
    return false;
  }
  RackTestPosition position;
  make_position(test, test->self_play_game, (int)random_below(test, 2), tiles,
                shape->mover_tiles, tiles + shape->mover_tiles,
                shape->other_tiles, &position);
  Solution solution;
  if (!solve_and_check(test, &position, &solution)) {
    return false;
  }
  *kinds = classify_shape_position(test->game);
  return true;
}

static void test_rack_shapes(RackTest *test) {
  const RackShape shapes[] = {
      {RACK_SIZE, 1}, {RACK_SIZE, 2}, {RACK_SIZE, 3}, {1, RACK_SIZE},
      {2, RACK_SIZE}, {3, RACK_SIZE}, {1, 1},         {2, 2},
      {3, 2},         {3, 3},
  };
  const int num_shapes = (int)(sizeof(shapes) / sizeof(shapes[0]));
  const int wanted = 3 * test->options.scale;
  test->kinds = (KindCounts){.names = SHAPE_KIND_NAMES,
                             .num_kinds = NUM_SHAPE_KINDS,
                             .required = all_kinds(NUM_SHAPE_KINDS),
                             .wanted = wanted};
  uint64_t game_number = test->options.seed;
  int num_wanted_positions = 0;
  for (int shape_idx = 0; shape_idx < num_shapes; shape_idx++) {
    const RackShape *shape = &shapes[shape_idx];
    if (shape->mover_tiles > RACK_SIZE || shape->other_tiles > RACK_SIZE) {
      continue;
    }
    num_wanted_positions += wanted;
    int found = 0;
    while (found < wanted) {
      take_next_game(test, &game_number);
      uint32_t kinds = 0;
      if (!try_rack_shape(test, game_number, shape, NULL, &kinds)) {
        continue;
      }
      found++;
      count_kinds(&test->kinds, kinds);
    }
  }
  assert(test->totals.positions == num_wanted_positions);
  // A blank comes last to few games, so some are held back for it: one, then
  // both, with fewer tiles beside them than would be too many to search.
  const RackShape blank_shapes[] = {{2, 1}, {2, 2}, {SMALL_RACK_SIZE, 1}};
  const int num_blank_shapes =
      (int)(sizeof(blank_shapes) / sizeof(blank_shapes[0]));
  Rack blanks;
  while (needs_kinds(&test->kinds, test->kinds.required)) {
    take_next_game(test, &game_number);
    rack_set_dist_size_and_reset(&blanks, ld_get_size(game_get_ld(test->game)));
    rack_add_letters(&blanks, BLANK_MACHINE_LETTER,
                     1 + (int)random_below(test, 2));
    uint32_t kinds = 0;
    if (try_rack_shape(test, game_number,
                       &blank_shapes[random_below(test, num_blank_shapes)],
                       &blanks, &kinds)) {
      count_kinds(&test->kinds, kinds);
    }
  }
  report_kinds("rack shapes", &test->kinds);
  report_group(test, "rack shapes", 4 * wanted);
}

// The shapes in Polish, whose 32 letters are the most that a small move holds
// with a RACK_SIZE of 8.
static void test_polish_shapes(RackTest *test) {
  test_rack_shapes(test);
  printf("endgamerack Polish: %d best lines with a letter past %d\n",
         test->num_late_letter_lines, LAST_ENGLISH_LETTER);
  assert(test->num_late_letter_lines >= MIN_LATE_LETTER_LINES);
}

// ---------------------------------------------------------------------------
// Stuck tiles.
// ---------------------------------------------------------------------------

// The kinds of position the group must hold so many of each of. One position
// can be of several kinds. "Stuck" is a tile in none of its player's plays.
typedef enum {
  // The opponent holds a stuck tile, and the player on turn a full rack.
  STUCK_OPPONENT_FULL_RACK,
  // The same, and the best line places LONG_ONE_TILE_RUN of its tiles or more
  // one at a time.
  STUCK_FULL_RACK_ONE_BY_ONE,
  // The opponent holds one, and in the best line a player places one tile at a
  // time for several turns.
  STUCK_OPPONENT_ONE_BY_ONE,
  STUCK_MOVER,
  // The game ends on passes with both players holding tiles.
  STUCK_BOTH_AT_THE_END,
  // The opponent can only pass, and what would be best if that stayed so gives
  // one of their tiles a play, so the right move is another.
  STUCK_OPENING_AVOIDED,
  // The best line lets the opponent place a stuck tile after all.
  STUCK_OPENING_ALLOWED,
  // The player on turn makes a play for their own stuck tile.
  STUCK_SETUP,
  // One rack holds two stuck tiles or more.
  STUCK_TWO_IN_A_RACK,
  // Passing is better than every play, and there are plays.
  STUCK_PASS_IS_BEST,
  // A player with a play passes later in the best line.
  STUCK_PASS_LATER,
  NUM_STUCK_KINDS,
} stuck_kind_t;

static const char *const STUCK_KIND_NAMES[NUM_STUCK_KINDS] = {
    "the opponent stuck and a full rack",
    "the opponent stuck and a full rack played one by one",
    "the opponent stuck and tiles played one by one",
    "the player on turn stuck",
    "both holding tiles at the end",
    "opening a play for the opponent avoided",
    "opening a play for the opponent allowed",
    "a play set up for one's own stuck tile",
    "two stuck tiles in a rack",
    "a pass better than every play",
    "a pass chosen later",
};

// Tiles that are often left without a play.
#define HARD_TILES "QJXZKVVWWCCFFHHBBMMPPGGUUII"

// The tiles of the boards of one word: hard ones, and some to open plays for
// them. '?' is the blank.
#define WORD_BOARD_TILES "QJXZKVVWWCCFFHHBBMMPPGGUUIIYYOOEEAA?"

// Two tiles that make a word: placing the second can give the first, stuck
// until then, a play. The first are those with the fewest such words.
static const char *const OPENING_PAIRS[NUM_OPENING_PAIRS] = {
    "QI", "CH", "CH", "QI", "JO", "JA", "ZO", "KI"};

static MachineLetter letter_to_tile(const LetterDistribution *ld, char letter) {
  const char letters[2] = {letter, '\0'};
  return ld_hl_to_ml(ld, letters);
}

// Picks a pair of OPENING_PAIRS and some of HARD_TILES to hold back from a
// game, so that they are unseen at its end far more often than they would be.
static void hold_back_hard_tiles(RackTest *test, Rack *held_back) {
  const LetterDistribution *ld = game_get_ld(test->game);
  rack_set_dist_size_and_reset(held_back, ld_get_size(ld));
  const char *pair = OPENING_PAIRS[random_below(test, NUM_OPENING_PAIRS)];
  rack_add_letter(held_back, letter_to_tile(ld, pair[0]));
  rack_add_letter(held_back, letter_to_tile(ld, pair[1]));
  if (random_below(test, 4) == 0) {
    rack_add_letter(held_back, BLANK_MACHINE_LETTER);
  }
  const char *letters = HARD_TILES;
  const int num_letters = (int)strlen(letters);
  const int num_picks = 1 + (int)random_below(test, 2 * RACK_SIZE - 2);
  for (int pick_idx = 0; pick_idx < num_picks; pick_idx++) {
    const MachineLetter ml =
        letter_to_tile(ld, letters[random_below(test, num_letters)]);
    if (rack_get_letter(held_back, ml) < ld_get_dist(ld, ml)) {
      rack_add_letter(held_back, ml);
    }
  }
}

// Splits the tiles into those with no play on their own, first, and the rest.
// Returns how many come first.
static int move_stuck_tiles_first(RackTest *test, const Game *game,
                                  MachineLetter *tiles, int num_tiles) {
  int num_stuck_tiles = 0;
  for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
    Game *drop_game = test->drop_game;
    game_copy(drop_game, game);
    set_rack(drop_game, 0, &tiles[tile_idx], 1);
    int num_stuck = 0;
    find_stuck_tiles(test, drop_game, 0, &num_stuck);
    if (num_stuck > 0) {
      const MachineLetter tile = tiles[tile_idx];
      tiles[tile_idx] = tiles[num_stuck_tiles];
      tiles[num_stuck_tiles++] = tile;
    }
  }
  return num_stuck_tiles;
}

// How many tiles a deal gives the player on turn and the opponent, of those
// with no play on their own and of the rest.
typedef struct StuckDeal {
  int mover_stuck;
  int mover_free;
  int other_stuck;
  int other_free;
  // Whether the tiles are to hold one of OPENING_PAIRS, the opponent getting
  // the stuck tile and the player on turn the other.
  bool has_opening_pair;
} StuckDeal;

// A deal likely to make a position of this kind.
static StuckDeal choose_stuck_deal(RackTest *test, stuck_kind_t kind,
                                   int num_stuck) {
  StuckDeal deal = {0};
  switch (kind) {
  case STUCK_OPPONENT_FULL_RACK:
  case STUCK_FULL_RACK_ONE_BY_ONE:
    deal.other_stuck = 1 + (int)random_below(test, 2);
    // Mostly stuck tiles, as a full rack that can play them all in any order
    // is more than the brute force can take.
    deal.mover_free = 1 + (int)random_below(test, 3);
    if (deal.mover_free > RACK_SIZE) {
      deal.mover_free = RACK_SIZE;
    }
    deal.mover_stuck = RACK_SIZE - deal.mover_free;
    if (deal.mover_stuck > num_stuck - deal.other_stuck) {
      deal.mover_free += deal.mover_stuck - (num_stuck - deal.other_stuck);
      deal.mover_stuck = num_stuck - deal.other_stuck;
    }
    break;
  case STUCK_OPPONENT_ONE_BY_ONE:
    deal.other_stuck = 1;
    deal.mover_free = SMALL_RACK_SIZE + (int)random_below(test, 2);
    break;
  case STUCK_MOVER:
    deal.mover_stuck = 1;
    deal.mover_free = (int)random_below(test, 3);
    deal.other_free = 1 + (int)random_below(test, 3);
    break;
  case STUCK_BOTH_AT_THE_END:
    deal.mover_stuck = 1;
    deal.mover_free = (int)random_below(test, 3);
    deal.other_stuck = 1;
    deal.other_free = (int)random_below(test, 2);
    break;
  case STUCK_SETUP:
    deal.mover_stuck = 1;
    deal.mover_free = 1 + (int)random_below(test, 3);
    deal.other_stuck = 1;
    break;
  case STUCK_TWO_IN_A_RACK:
    deal.mover_stuck = 2 * (int)random_below(test, 2);
    deal.other_stuck = 2 - deal.mover_stuck;
    deal.mover_free = (int)random_below(test, 3);
    deal.other_free = deal.other_stuck == 0 ? 1 : 0;
    break;
  case STUCK_OPENING_AVOIDED:
  case STUCK_OPENING_ALLOWED:
    deal.has_opening_pair = random_below(test, 2) == 0;
    deal.other_stuck = 1;
    deal.other_free = (int)random_below(test, 2);
    deal.mover_stuck = (int)random_below(test, 2);
    deal.mover_free = 1 + (int)random_below(test, 2);
    break;
  case STUCK_PASS_IS_BEST:
  case STUCK_PASS_LATER:
  case NUM_STUCK_KINDS:
    // With a tile of their own that can't go, a player gains little by a play
    // that lets the opponent out.
    deal.has_opening_pair = random_below(test, 2) == 0;
    deal.other_stuck = 1;
    deal.mover_stuck = 1;
    deal.mover_free = 1 + (int)random_below(test, 2);
    if (RACK_SIZE == 2) {
      // Three tiles in all have next to no line with a pass chosen later.
      deal.other_free = (int)random_below(test, 2);
    }
    break;
  }
  return deal;
}

// Moves the first of `tiles` that is `wanted` to the front. Returns whether
// there is one.
static bool move_tile_first(MachineLetter *tiles, int num_tiles,
                            MachineLetter wanted) {
  for (int tile_idx = 0; tile_idx < num_tiles; tile_idx++) {
    if (tiles[tile_idx] == wanted) {
      tiles[tile_idx] = tiles[0];
      tiles[0] = wanted;
      return true;
    }
  }
  return false;
}

// Deals the tiles, the first num_stuck of which have no play on their own.
// Returns false if they don't go round.
static bool deal_stuck_position(RackTest *test, const Game *board_game,
                                const StuckDeal *deal, MachineLetter *tiles,
                                int num_stuck, int num_tiles,
                                RackTestPosition *position) {
  const int num_mover_tiles = deal->mover_stuck + deal->mover_free;
  const int num_other_tiles = deal->other_stuck + deal->other_free;
  MachineLetter *free_tiles = tiles + num_stuck;
  const int num_free = num_tiles - num_stuck;
  if (num_mover_tiles == 0 || num_mover_tiles > RACK_SIZE ||
      num_other_tiles == 0 || num_other_tiles > RACK_SIZE ||
      deal->mover_stuck < 0 ||
      deal->mover_stuck + deal->other_stuck > num_stuck ||
      deal->mover_free + deal->other_free > num_free) {
    return false;
  }
  if (deal->has_opening_pair) {
    bool has_pair = false;
    const LetterDistribution *ld = game_get_ld(board_game);
    for (int pair_idx = 0; pair_idx < NUM_OPENING_PAIRS && !has_pair;
         pair_idx++) {
      const char *pair = OPENING_PAIRS[pair_idx];
      has_pair =
          move_tile_first(tiles, num_stuck, letter_to_tile(ld, pair[0])) &&
          move_tile_first(free_tiles, num_free, letter_to_tile(ld, pair[1]));
    }
    if (!has_pair) {
      return false;
    }
  }
  MachineLetter mover_tiles[RACK_SIZE];
  MachineLetter other_tiles[RACK_SIZE];
  memcpy(other_tiles, tiles, (size_t)deal->other_stuck);
  memcpy(mover_tiles, tiles + deal->other_stuck, (size_t)deal->mover_stuck);
  memcpy(mover_tiles + deal->mover_stuck, free_tiles, (size_t)deal->mover_free);
  memcpy(other_tiles + deal->other_stuck, free_tiles + deal->mover_free,
         (size_t)deal->other_free);
  make_position(test, board_game, (int)random_below(test, 2), mover_tiles,
                num_mover_tiles, other_tiles, num_other_tiles, position);
  return true;
}

// Whether playing as though the opponent could never do but pass is a mistake:
// none of the moves that would then be best is right against the real one.
static bool ignoring_the_opponent_loses(RackTest *test, const Game *game,
                                        const Solution *solution) {
  BruteForce *brute = test->brute;
  brute->frozen_player = 1 - game_get_player_on_turn_index(game);
  brute_set_root(brute, game, /*two_passes_end=*/true, test->node_limit);
  const Equity frozen_value = brute_value(brute, 0);
  int num_moves = 0;
  Move *moves = brute_generate(brute, game, &num_moves);
  int num_best = 0;
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    if (brute_move_reaches(brute, 0, &moves[move_idx], frozen_value)) {
      moves[num_best++] = moves[move_idx];
    }
  }
  brute->frozen_player = -1;
  bool finished = !brute->gave_up;
  brute_set_root(brute, game, /*two_passes_end=*/true, test->node_limit);
  bool any_is_right = false;
  for (int best_idx = 0; finished && !any_is_right && best_idx < num_best;
       best_idx++) {
    any_is_right =
        brute_move_reaches(brute, 0, &moves[best_idx], solution->value);
  }
  finished = finished && !brute->gave_up;
  free(moves);
  return finished && !any_is_right;
}

// Whether the best move is a pass that no play equals.
static bool only_pass_is_best(RackTest *test, const Game *game,
                              const Solution *solution) {
  if (move_get_type(&solution->line.moves[0]) != GAME_EVENT_PASS) {
    return false;
  }
  // The line takes the first of equal moves, and passes come last.
  BruteForce *brute = test->brute;
  int num_moves = 0;
  free(brute_generate(brute, game, &num_moves));
  return num_moves > 1;
}

// Returns bit kind for each kind the position is of. The brute force's root
// must be the position; it may be left at another search of it.
static uint32_t classify_stuck_position(RackTest *test, const Game *game,
                                        const Solution *solution) {
  const int mover = game_get_player_on_turn_index(game);
  const int opponent = 1 - mover;
  const BestLine *line = &solution->line;
  uint32_t kinds = 0;
  if (solution->num_stuck[opponent] > 0 &&
      count_rack_tiles(game, mover) == RACK_SIZE) {
    kinds |= UINT32_C(1) << STUCK_OPPONENT_FULL_RACK;
    if (line->longest_one_tile_run >= LONG_ONE_TILE_RUN) {
      kinds |= UINT32_C(1) << STUCK_FULL_RACK_ONE_BY_ONE;
    }
  }
  if (solution->num_stuck[opponent] > 0 &&
      line->longest_one_tile_run >= SMALL_RACK_SIZE) {
    kinds |= UINT32_C(1) << STUCK_OPPONENT_ONE_BY_ONE;
  }
  if (solution->num_stuck[mover] > 0) {
    kinds |= UINT32_C(1) << STUCK_MOVER;
  }
  if (line->ends_on_passes) {
    kinds |= UINT32_C(1) << STUCK_BOTH_AT_THE_END;
  }
  if (line->plays_stuck_tile[opponent]) {
    kinds |= UINT32_C(1) << STUCK_OPENING_ALLOWED;
  }
  if (line->plays_stuck_tile[mover]) {
    kinds |= UINT32_C(1) << STUCK_SETUP;
  }
  if (solution->num_stuck[0] >= 2 || solution->num_stuck[1] >= 2) {
    kinds |= UINT32_C(1) << STUCK_TWO_IN_A_RACK;
  }
  if (only_pass_is_best(test, game, solution)) {
    kinds |= UINT32_C(1) << STUCK_PASS_IS_BEST;
  }
  if (line->num_chosen_passes >
      (move_get_type(&solution->line.moves[0]) == GAME_EVENT_PASS ? 1 : 0)) {
    kinds |= UINT32_C(1) << STUCK_PASS_LATER;
  }
  if (solution->num_stuck[opponent] == count_rack_tiles(game, opponent) &&
      ignoring_the_opponent_loses(test, game, solution)) {
    kinds |= UINT32_C(1) << STUCK_OPENING_AVOIDED;
  }
  return kinds;
}

// Plays a game with some hard tiles held back and sets `tiles` to those, with
// the tiles on the racks: first the num_stuck with no play on their own, and
// then the rest. The game goes on until the bag is empty, or a little longer,
// or only for a few moves. A board of a few words, with the rest of the bag
// dropped, is no less an endgame, and on it far more tiles are stuck and far
// more plays open something. Returns false if there is no such tile.
static bool play_stuck_game(RackTest *test, uint64_t game_number,
                            MachineLetter *tiles, int *num_stuck,
                            int *num_tiles) {
  Rack held_back;
  hold_back_hard_tiles(test, &held_back);
  start_self_play(test, game_number, &held_back);
  if (random_below(test, 2) == 0) {
    if (!continue_self_play(test, 1 + (int)random_below(test, 6),
                            /*stops_at_empty_bag=*/true)) {
      return false;
    }
  } else if (!continue_self_play(test, INT32_MAX,
                                 /*stops_at_empty_bag=*/true) ||
             !continue_self_play(test, (int)random_below(test, 3),
                                 /*stops_at_empty_bag=*/false)) {
    return false;
  }
  *num_tiles =
      shuffle_unseen_tiles(test, test->self_play_game, &held_back, tiles);
  *num_stuck =
      move_stuck_tiles_first(test, test->self_play_game, tiles, *num_tiles);
  return *num_stuck > 0;
}

// With no bonus for it, a play of the whole rack is a play like any other, so a
// position whose racks hold up to so many tiles is worth the same whatever
// RACK_SIZE is, if they fit.
typedef struct KnownPosition {
  int board_dim; // 0 for any
  // The most tiles either player holds.
  int num_tiles;
  int player_on_turn;
  // For the player on turn, without a bingo bonus.
  int value;
  const char *cgp;
} KnownPosition;

// Checks a known position with the arguments of the first num_variants
// variants. Its best line must have a player place one tile on min_run turns in
// a row or more.
static void check_known_position(RackTest *test, const KnownPosition *known,
                                 const char *cgp, int num_variants,
                                 int min_run) {
  RackTestPosition position = {.player_on_turn = known->player_on_turn};
  (void)snprintf(position.cgp, sizeof(position.cgp), "%s", cgp);
  Game *const games[2] = {test->no_bonus_game, test->game};
  for (int game_idx = 0; game_idx < 2; game_idx++) {
    Game *game = games[game_idx];
    load_position(game, &position);
    test->node_limit = BRUTE_NODE_ROOM;
    Solution solution;
    const bool finished = solve_by_brute_force(test, game, &solution);
    assert(finished);
    // The value is not known where a play can earn the bonus.
    const bool is_known = game_idx == 0 || known->num_tiles < RACK_SIZE;
    if (is_known && equity_to_int(solution.value) != known->value) {
      report_failed_position(test, &position, "known value", known->value,
                             equity_to_int(solution.value));
    }
    if (is_known && solution.line.longest_one_tile_run < min_run) {
      report_failed_position(test, &position, "one-tile turns in a row",
                             min_run, solution.line.longest_one_tile_run);
    }
    count_position(test, game, &position, &solution);
    for (int variant = 0; variant < num_variants; variant++) {
      check_solver(test, game, &position, &solution, MAX_SEARCH_DEPTH,
                   (solver_variant_t)variant);
    }
    if (known->num_tiles == RACK_SIZE) {
      check_incremental_depths(test, game, &position, FULL_RACK_MAX_DEPTH);
      check_reported_lines(test, game, &position);
    }
  }
}

// Positions of two tiles a side at most, whose values can be worked out by
// hand. Each is a word in the middle row of an empty board, and none of the
// plays that count reach a square whose bonus differs between the boards.
static const KnownPosition HAND_MADE_POSITIONS[] = {
    // Neither tile makes a word of two letters with any of these or extends
    // the word, so both pass: -4 for the V and +10 for the opponent's Q.
    {0, 2, 0, 6, "CWTCH V/Q"},
    // The same with two Vs: -8 + 10.
    {0, 2, 0, 2, "CWTCH VV/Q"},
    // The Q has no play while no I is on the board, so the best is to go out in
    // two turns with a pass between, each tile where it scores most: A above
    // the W, on a double letter, is 2 + 4, and E below them, on another, makes
    // AWE for 1 + 4 + 2. The Q adds 20: 6 + 7 + 20.
    {0, 2, 0, 33, "CWTCH AE/Q"},
    // An I would let the Q go in QI. Below the last H it scores most, 4 + 1,
    // and there the squares on either side of it can't take the Q: one is
    // below the C, and the other makes IQ. Then all pass: 5 - 4 + 10.
    {0, 2, 0, 11, "CWTCH IV/Q"},
    // Here the I goes only below the P, for PI, and the square on its left is
    // free. PI scores 3 + 2, on a double letter, and QI in reply 11, with 8 for
    // the V: 5 - 19 = -14. A pass, which the opponent has to answer with one,
    // is worth -5 + 10.
    {0, 2, 0, 5, "PWR IV/Q"},
    // The opponent threatens COX. HOX, for 13, takes its place but gives the C
    // a play above the H, on a plain square, for 7, and 10 for the K: 13 - 17.
    // Anything else is worse, passing too, which gives COX.
    {0, 2, 0, -4, "OX KH/C"},
};

// A known position and the turns in a row, or more, on which its best line has
// one player place one tile.
typedef struct OneByOnePosition {
  KnownPosition known;
  int one_tile_run;
} OneByOnePosition;

// Racks whose best play puts their tiles down one at a time, all of them or all
// but one or two, while the opponent, whose only tile is stuck, passes. Few
// positions are like it, too few to find anew in each run.
static const OneByOnePosition ONE_BY_ONE_POSITIONS[] = {
    {{15, 3, 1, 39,
      "15/15/15/15/15/15/15/3GRUNT7/15/15/15/15/15/15/15 J/KLR 400/400 0"},
     3},
    {{15, 4, 1, 38,
      "15/15/15/15/15/15/15/6GALLOW3/15/15/15/15/15/15/15 C/GVVX 400/400 0"},
     4},
    {{15, 5, 0, 45,
      "15/15/15/15/15/15/15/3FRIGS7/15/15/15/15/15/15/15 BCHPT/W 400/400 0"},
     5},
    {{15, 6, 1, 83,
      "15/15/15/15/15/15/15/5UPO7/15/15/15/15/15/15/15 Q/BCJLMP 400/400 0"},
     6},
    {{15, 7, 0, 76,
      "15/15/15/15/15/15/15/7RUGBY3/15/15/15/15/15/15/15 CCEGMMS/Z 400/400 0"},
     7},
    {{15, 8, 0, 53,
      "15/15/15/15/15/15/15/7SCREW3/15/15/15/15/15/15/15 KLPRRTTW/V 400/400 0"},
     6},
    {{15, 8, 1, 44,
      "15/15/15/15/15/15/6BIEN5/6IO7/15/15/15/15/15/15/15 V/GHNNRSWX 400/400 "
      "0"},
     6},
    // Here the player with the stuck tile is on turn.
    {{15, 8, 0, -63,
      "15/15/15/15/15/15/15/7PRICY3/15/15/15/15/15/15/15 W/BLNNSTVZ 400/400 0"},
     6},
    {{15, 8, 1, 73,
      "15/15/15/15/15/15/6JAG6/3ZOEAE7/15/15/15/15/15/15/15 Q/BCDLMRTW 400/400 "
      "0"},
     7},
    {{21, 5, 0, 51,
      "21/21/21/21/21/21/14J6/14A6/14N6/14N6/10PINNY6/21/21/21/21/21/21/21/21/"
      "21/21 CCCHL/V 400/400 0"},
     5},
    {{21, 6, 1, 52,
      "21/21/21/21/21/21/21/21/21/21/6VERBAL9/21/21/21/21/21/21/21/21/21/21 "
      "V/CMMMPS 400/400 0"},
     6},
    {{21, 7, 0, 36,
      "21/21/21/21/21/21/21/21/21/9O11/7VEHM10/21/21/21/21/21/21/21/21/21/21 "
      "GGIQRTV/Q 400/400 0"},
     6},
    {{21, 8, 1, 32,
      "21/21/21/21/21/21/21/21/21/21/8EFF10/21/21/21/21/21/21/21/21/21/21 "
      "U/ABDKNNQV 400/400 0"},
     6},
    {{21, 8, 1, 72,
      "21/21/21/21/21/21/21/21/21/21/10LATEX6/21/21/21/21/21/21/21/21/21/21 "
      "Q/CFHKLPQW 400/400 0"},
     7},
};

// Makes the CGP of one of HAND_MADE_POSITIONS from its word and racks.
static void write_hand_made_cgp(const char *word_and_racks, char *cgp,
                                size_t cgp_size) {
  const char *racks = strchr(word_and_racks, ' ') + 1;
  const int word_length = (int)(racks - word_and_racks) - 1;
  const int num_before = (BOARD_DIM - word_length) / 2;
  StringBuilder *builder = string_builder_create();
  for (int row = 0; row < BOARD_DIM; row++) {
    string_builder_add_string(builder, row == 0 ? "" : "/");
    if (row == BOARD_DIM / 2) {
      string_builder_add_formatted_string(builder, "%d%.*s%d", num_before,
                                          word_length, word_and_racks,
                                          BOARD_DIM - num_before - word_length);
    } else {
      string_builder_add_int(builder, BOARD_DIM);
    }
  }
  string_builder_add_formatted_string(builder, " %s 400/400 0", racks);
  assert(string_builder_length(builder) < cgp_size);
  (void)snprintf(cgp, cgp_size, "%s", string_builder_peek(builder));
  string_builder_destroy(builder);
}

static void check_hand_made_positions(RackTest *test) {
  const int num_positions =
      (int)(sizeof(HAND_MADE_POSITIONS) / sizeof(HAND_MADE_POSITIONS[0]));
  for (int position_idx = 0; position_idx < num_positions; position_idx++) {
    const KnownPosition *known = &HAND_MADE_POSITIONS[position_idx];
    char cgp[RACK_TEST_CGP_SIZE];
    write_hand_made_cgp(known->cgp, cgp, sizeof(cgp));
    check_known_position(test, known, cgp, NUM_SOLVER_VARIANTS, 0);
  }
  report_group(test, "hand-made stuck tiles", 0);
}

static void check_one_by_one_positions(RackTest *test) {
  const int num_positions =
      (int)(sizeof(ONE_BY_ONE_POSITIONS) / sizeof(ONE_BY_ONE_POSITIONS[0]));
  for (int position_idx = 0; position_idx < num_positions; position_idx++) {
    const OneByOnePosition *one_by_one = &ONE_BY_ONE_POSITIONS[position_idx];
    const KnownPosition *known = &one_by_one->known;
    if (known->board_dim == BOARD_DIM && known->num_tiles <= RACK_SIZE) {
      check_known_position(test, known, known->cgp, NUM_SOLVER_VARIANTS,
                           one_by_one->one_tile_run);
    }
  }
  // The smallest rack of either board's.
  report_group(test, "one-by-one stuck tiles", RACK_SIZE >= 5 ? 2 : 0);
}

// Finds and checks positions until there are enough of each kind that
// test->kinds requires, going on from *game_number.
static void check_stuck_kinds(RackTest *test, uint64_t *game_number) {
  KindCounts *counts = &test->kinds;
  while (needs_kinds(counts, counts->required)) {
    take_next_game(test, game_number);
    MachineLetter tiles[MAX_UNSEEN_TILES];
    int num_stuck = 0;
    int num_tiles = 0;
    if (!play_stuck_game(test, *game_number, tiles, &num_stuck, &num_tiles)) {
      continue;
    }
    // Deals for each kind in turn there are too few of.
    for (int deal_idx = 0; deal_idx < NUM_STUCK_KINDS * STUCK_DEALS_PER_KIND;
         deal_idx++) {
      const int kind = deal_idx % NUM_STUCK_KINDS;
      if (!needs_kinds(counts, counts->required & (UINT32_C(1) << kind))) {
        continue;
      }
      shuffle_tiles(test, tiles, num_stuck);
      shuffle_tiles(test, tiles + num_stuck, num_tiles - num_stuck);
      const StuckDeal deal =
          choose_stuck_deal(test, (stuck_kind_t)kind, num_stuck);
      RackTestPosition position;
      Solution solution;
      if (!deal_stuck_position(test, test->self_play_game, &deal, tiles,
                               num_stuck, num_tiles, &position) ||
          !solve_found_position(test, &position, &solution)) {
        continue;
      }
      // The solver takes little time beside the brute force, so each position
      // solved is checked, whether or not it is of a kind still wanted.
      count_position(test, test->game, &position, &solution);
      check_next_variant(test, &position, &solution);
      const uint32_t kinds =
          classify_stuck_position(test, test->game, &solution);
      if (!needs_kinds(counts, kinds)) {
        continue;
      }
      count_kinds(counts, kinds);
      check_played_moves(test, test->game, &position, &solution);
      const bool finished = solve_by_brute_force(test, test->game, &solution);
      assert(finished);
      check_solver(test, test->game, &position, &solution, MAX_SEARCH_DEPTH,
                   SOLVER_VARIANT_DEFAULT);
      check_next_variant(test, &position, &solution);
    }
  }
}

static void test_stuck_tiles(RackTest *test) {
  check_hand_made_positions(test);
  check_one_by_one_positions(test);
  test->node_limit = test->options.node_limit;
  test->kinds = (KindCounts){.names = STUCK_KIND_NAMES,
                             .num_kinds = NUM_STUCK_KINDS,
                             .required = all_kinds(NUM_STUCK_KINDS),
                             .wanted = 2 * test->options.scale};
  if (test->options.scale == 1) {
    // These take longer to find than all the others together, and
    // ONE_BY_ONE_POSITIONS will do for the default run.
    test->kinds.required &= ~(UINT32_C(1) << STUCK_FULL_RACK_ONE_BY_ONE);
  }
  if (RACK_SIZE == 2) {
    // The other tile of the rack alone hardly ever makes a play for one that
    // the two together don't have.
    test->kinds.required &= ~(UINT32_C(1) << STUCK_SETUP);
  }
  uint64_t game_number = test->options.seed;
  check_stuck_kinds(test, &game_number);
  // More of the full racks, as no other kind is sure to have one.
  test->kinds.required = UINT32_C(1) << STUCK_OPPONENT_FULL_RACK;
  test->kinds.wanted = STUCK_FULL_RACKS * test->options.scale;
  check_stuck_kinds(test, &game_number);
  report_kinds("stuck tiles", &test->kinds);
  report_group(test, "stuck tiles", test->kinds.wanted);
}

// ---------------------------------------------------------------------------
// Checks of one position that other ways of asking agree.
// ---------------------------------------------------------------------------

// Sets the scores so that the best play ends the game `final_spread` points
// ahead for the player on turn.
static void set_final_spread(const Game *game, const Solution *solution,
                             int final_spread) {
  const int mover = game_get_player_on_turn_index(game);
  player_set_score(game_get_player(game, 1 - mover), int_to_equity(400));
  player_set_score(game_get_player(game, mover),
                   int_to_equity(400 + final_spread) - solution->value);
}

static int sign_of(int value) { return (value > 0) - (value < 0); }

// The final spread the last solve reports for the player on turn.
static int get_solved_spread(const RackTest *test, const Game *game) {
  return endgame_results_get_pvline(test->results, ENDGAME_RESULT_BEST)->score +
         equity_to_int(spread_of(game, game_get_player_on_turn_index(game)));
}

// Solves that ask only who wins, or which side of a bound the value is on, for
// a game the best play loses by a point, ties and wins by a point.
static void check_windows(RackTest *test, const Game *game,
                          const RackTestPosition *solved_position,
                          const Solution *solution, int plies) {
  for (int final_spread = -1; final_spread <= 1; final_spread++) {
    set_final_spread(game, solution, final_spread);
    for (int uses_probe = 0; uses_probe < 2; uses_probe++) {
      EndgameArgs args;
      fill_solver_args(test, game, plies, SOLVER_VARIANT_DEFAULT, &args);
      args.first_win = true;
      args.first_win_probe = uses_probe != 0;
      run_solver(test, &args);
      const int sign = sign_of(get_solved_spread(test, game));
      if (sign != final_spread) {
        const RackTestPosition position = name_solve(
            test, game, solved_position,
            uses_probe ? "first win with a probe" : "first win", plies);
        report_failed_position(test, &position, "sign of a first-win solve",
                               final_spread, sign);
      }
    }
    EndgameArgs args;
    fill_solver_args(test, game, plies, SOLVER_VARIANT_DEFAULT, &args);
    args.use_initial_window = true;
    args.initial_alpha = -1;
    args.initial_beta = 0;
    run_solver(test, &args);
    const bool reaches = get_solved_spread(test, game) >= 0;
    if (reaches != (final_spread >= 0)) {
      const RackTestPosition position =
          name_solve(test, game, solved_position, "null window", plies);
      report_failed_position(test, &position, "null window reached",
                             final_spread >= 0, reaches);
    }
  }
}

// The same position with the board's rows and columns exchanged.
static void transpose_position(const Game *game, RackTestPosition *position) {
  const Board *board = game_get_board(game);
  const LetterDistribution *ld = game_get_ld(game);
  StringBuilder *builder = string_builder_create();
  for (int old_col = 0; old_col < BOARD_DIM; old_col++) {
    if (old_col > 0) {
      string_builder_add_char(builder, '/');
    }
    int num_empty = 0;
    for (int old_row = 0; old_row < BOARD_DIM; old_row++) {
      const MachineLetter ml = board_get_letter(board, old_row, old_col);
      if (ml == ALPHABET_EMPTY_SQUARE_MARKER) {
        num_empty++;
        continue;
      }
      if (num_empty > 0) {
        string_builder_add_int(builder, num_empty);
        num_empty = 0;
      }
      string_builder_add_user_visible_letter(builder, ld, ml);
    }
    if (num_empty > 0) {
      string_builder_add_int(builder, num_empty);
    }
  }
  // The racks, scores and scoreless turns stay as they are.
  RackTestPosition original;
  write_position(game, &original);
  string_builder_add_string(builder, strchr(original.cgp, ' '));
  assert(string_builder_length(builder) < sizeof(position->cgp));
  (void)snprintf(position->cgp, sizeof(position->cgp), "%s",
                 string_builder_peek(builder));
  position->player_on_turn = original.player_on_turn;
  position->variant_name = NULL;
  position->plies = 0;
  position->has_no_bonus = false;
  string_builder_destroy(builder);
}

static bool layout_is_symmetric(const Game *game) {
  const Board *board = game_get_board(game);
  for (int first = 0; first < BOARD_DIM; first++) {
    for (int second = 0; second < first; second++) {
      if (board_get_bonus_square(board, first, second).raw !=
          board_get_bonus_square(board, second, first).raw) {
        return false;
      }
    }
  }
  return true;
}

// The position with the players' racks and turn exchanged.
static void exchange_players(RackTest *test, const Game *game,
                             RackTestPosition *position) {
  Game *exchanged = test->scratch_game;
  game_copy(exchanged, game);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    rack_copy(player_get_rack(game_get_player(exchanged, player_idx)),
              player_get_rack(game_get_player(game, 1 - player_idx)));
    player_set_score(game_get_player(exchanged, player_idx),
                     player_get_score(game_get_player(game, 1 - player_idx)));
  }
  game_set_player_on_turn_index(exchanged,
                                1 - game_get_player_on_turn_index(game));
  write_position(exchanged, position);
}

// The value a solve reports at each depth it completes.
typedef struct DepthValues {
  int num_depths;
  int depths[MAX_SEARCH_DEPTH];
  int values[MAX_SEARCH_DEPTH];
} DepthValues;

static void record_depth_value(int depth, int32_t value,
                               const PVLine *pv_line __attribute__((unused)),
                               const Game *game __attribute__((unused)),
                               const PVLine *ranked_pvs __attribute__((unused)),
                               int num_ranked_pvs __attribute__((unused)),
                               void *user_data) {
  DepthValues *depth_values = (DepthValues *)user_data;
  assert(depth_values->num_depths < MAX_SEARCH_DEPTH);
  depth_values->depths[depth_values->num_depths] = depth;
  depth_values->values[depth_values->num_depths] = value;
  depth_values->num_depths++;
}

static void check_depth_value(const RackTest *test, const Game *game,
                              const RackTestPosition *solved_position,
                              const char *variant_name, const int *low_values,
                              const int *high_values, int depth, int value) {
  const RackTestPosition position =
      name_solve(test, game, solved_position, variant_name, depth);
  if (value < low_values[depth]) {
    report_failed_position(test, &position, "too low a value for the depth",
                           low_values[depth], value);
  }
  if (value > high_values[depth]) {
    report_failed_position(test, &position, "too high a value for the depth",
                           high_values[depth], value);
  }
}

// Solves the position to every depth up to the length of the game, and once
// stepping through the depths. What a solve cannot see it guesses, but the
// value of N plies must lie between those of N plies followed by the worst and
// the best that could happen, for each player. The two meet, at the position's
// value, by the last depth. Returns false when the bounds take more than
// `node_limit` nodes, or the game more plies than a solve can.
static bool check_depths(RackTest *test, const Game *game,
                         const RackTestPosition *position,
                         const Solution *solution, int node_limit) {
  const int mover = game_get_player_on_turn_index(game);
  // Every tile on its own, each after a pass, and a last pass.
  const int max_depth =
      2 * (count_rack_tiles(game, 0) + count_rack_tiles(game, 1)) + 2;
  if (max_depth > MAX_SEARCH_DEPTH) {
    test->totals.depths_too_big++;
    return false;
  }
  int low_values[MAX_SEARCH_DEPTH + 1] = {0};
  int high_values[MAX_SEARCH_DEPTH + 1] = {0};
  BruteForce *brute = test->brute;
  brute_set_root(brute, game, /*two_passes_end=*/true, node_limit);
  for (int depth = 1; depth <= max_depth; depth++) {
    low_values[depth] =
        equity_to_int(brute_depth_value(brute, 0, depth, 1 - mover));
    high_values[depth] =
        equity_to_int(brute_depth_value(brute, 0, depth, mover));
    if (brute->gave_up) {
      test->totals.depths_too_big++;
      return false;
    }
  }
  const int value = equity_to_int(solution->value);
  assert(low_values[max_depth] == value && high_values[max_depth] == value);
  check_incremental_depths(test, game, position, max_depth);
  // Depth 1 is left out: its guesses stop after one move of the playout, and
  // are not meant for the value of any line (see leaf_playout_is_capped).
  for (int depth = 2; depth <= max_depth; depth++) {
    for (int variant_idx = 0; variant_idx < 2; variant_idx++) {
      const solver_variant_t variant = variant_idx == 0
                                           ? SOLVER_VARIANT_DEFAULT
                                           : SOLVER_VARIANT_NO_PASS_BYPASS;
      check_depth_value(test, game, position, SOLVER_VARIANT_NAMES[variant],
                        low_values, high_values, depth,
                        solve_to_depth(test, game, depth, variant));
    }
  }
  DepthValues depth_values = {0};
  EndgameArgs args;
  fill_solver_args(test, game, max_depth, SOLVER_VARIANT_DEFAULT, &args);
  args.per_ply_callback = record_depth_value;
  args.per_ply_callback_data = &depth_values;
  run_solver(test, &args);
  assert(depth_values.num_depths > 0);
  for (int depth_idx = 0; depth_idx < depth_values.num_depths; depth_idx++) {
    if (depth_values.depths[depth_idx] > 1) {
      check_depth_value(test, game, position, "one solve through every depth",
                        low_values, high_values, depth_values.depths[depth_idx],
                        depth_values.values[depth_idx]);
    }
  }
  if (depth_values.values[depth_values.num_depths - 1] != value) {
    const RackTestPosition last_position = name_solve(
        test, game, position, "one solve through every depth", max_depth);
    report_failed_position(test, &last_position, "value at the last depth",
                           value,
                           depth_values.values[depth_values.num_depths - 1]);
  }
  return true;
}

// ---------------------------------------------------------------------------
// Plays of the whole rack, which earn the bonus, and of one tile less.
// ---------------------------------------------------------------------------

typedef enum {
  // The best move places RACK_SIZE tiles; and in which ways it does so.
  BONUS_PLAY_IS_BEST,
  BONUS_PLAY_ACROSS,
  BONUS_PLAY_DOWN,
  BONUS_PLAY_THROUGH_TILES,
  BONUS_PLAY_AT_THE_EDGE,
  // The best move places RACK_SIZE - 1 tiles, and earns no bonus.
  BONUS_MISSED_BY_ONE,
  // The opponent holds a full rack that has a play.
  BONUS_OPPONENT_THREATENS,
  // Without the bonus the best move is no longer best.
  BONUS_CHANGES_THE_MOVE,
  // The bonus is all that wins the game.
  BONUS_CHANGES_THE_WINNER,
  NUM_BONUS_KINDS,
} bonus_kind_t;

static const char *const BONUS_KIND_NAMES[NUM_BONUS_KINDS] = {
    "a bonus play best",
    "a bonus play across",
    "a bonus play down",
    "a bonus play through tiles",
    "a bonus play at the edge",
    "a play one tile short best",
    "an opponent's bonus play to come",
    "the bonus changing the best move",
    "the bonus changing the winner",
};

// Whether a player has a play of `num_placed` tiles on the board as it stands.
static bool has_play_of_size(RackTest *test, const Game *game, int player_idx,
                             int num_placed) {
  Game *turn_game = test->scratch_game;
  game_copy(turn_game, game);
  game_set_player_on_turn_index(turn_game, player_idx);
  int num_moves = 0;
  Move *moves = brute_generate(test->brute, turn_game, &num_moves);
  bool found = false;
  for (int move_idx = 0; moves != NULL && move_idx < num_moves; move_idx++) {
    found = found || move_get_tiles_played(&moves[move_idx]) == num_placed;
  }
  free(moves);
  return found;
}

// The bonus must be the whole difference between the plays of a game with it
// and of a game without, and only for plays of RACK_SIZE tiles.
static void check_play_bonuses(RackTest *test,
                               const RackTestPosition *position) {
  load_position(test->game, position);
  load_position(test->no_bonus_game, position);
  int num_moves = 0;
  int num_no_bonus_moves = 0;
  Move *moves = brute_generate(test->brute, test->game, &num_moves);
  Move *no_bonus_moves =
      brute_generate(test->brute, test->no_bonus_game, &num_no_bonus_moves);
  assert(num_moves == num_no_bonus_moves);
  int num_compared = 0;
  for (int move_idx = 0;
       move_idx < num_moves && num_compared < BONUS_PLAYS_COMPARED;
       move_idx++) {
    Move move = moves[move_idx];
    const int num_placed = move_get_tiles_played(&move);
    if (num_placed < RACK_SIZE - 1) {
      continue;
    }
    num_compared++;
    if (num_placed == RACK_SIZE) {
      move_set_score(&move, move_get_score(&move) -
                                int_to_equity(DEFAULT_BINGO_BONUS));
    }
    if (!brute_finds_play(no_bonus_moves, num_no_bonus_moves, &move)) {
      report_failed_position(test, position, "play's score without the bonus",
                             equity_to_int(move_get_score(&move)), num_placed);
    }
  }
  free(no_bonus_moves);
  free(moves);
}

static uint32_t classify_bonus_play(const Move *move) {
  if (move_get_tiles_played(move) == RACK_SIZE - 1) {
    return UINT32_C(1) << BONUS_MISSED_BY_ONE;
  }
  if (move_get_tiles_played(move) != RACK_SIZE) {
    return 0;
  }
  const bool vertical = board_is_dir_vertical(move_get_dir(move));
  const int along =
      vertical ? move_get_row_start(move) : move_get_col_start(move);
  const int across =
      vertical ? move_get_col_start(move) : move_get_row_start(move);
  uint32_t kinds = UINT32_C(1) << BONUS_PLAY_IS_BEST;
  kinds |= UINT32_C(1) << (vertical ? BONUS_PLAY_DOWN : BONUS_PLAY_ACROSS);
  if (move_get_tiles_length(move) > RACK_SIZE) {
    kinds |= UINT32_C(1) << BONUS_PLAY_THROUGH_TILES;
  }
  if (across == 0 || across == BOARD_DIM - 1 || along == 0 ||
      along + move_get_tiles_length(move) == BOARD_DIM) {
    kinds |= UINT32_C(1) << BONUS_PLAY_AT_THE_EDGE;
  }
  return kinds;
}

// Deals a full rack, or one tile less, to one player, and one to three tiles to
// the other.
static bool deal_bonus_position(RackTest *test, const Game *board_game,
                                RackTestPosition *position) {
  MachineLetter tiles[MAX_UNSEEN_TILES];
  const int num_tiles = shuffle_unseen_tiles(test, board_game, NULL, tiles);
  const bool mover_has_many = random_below(test, 3) != 0;
  const int num_many =
      mover_has_many && random_below(test, 3) == 0 ? RACK_SIZE - 1 : RACK_SIZE;
  const int num_few = 1 + (int)random_below(test, SMALL_RACK_SIZE);
  if (num_many + num_few > num_tiles) {
    return false;
  }
  const int mover = (int)random_below(test, 2);
  if (mover_has_many) {
    make_position(test, board_game, mover, tiles, num_many, tiles + num_many,
                  num_few, position);
  } else {
    make_position(test, board_game, mover, tiles + num_many, num_few, tiles,
                  num_many, position);
  }
  return true;
}

// The kinds that a position could be of, by the plays there are, before it is
// known which is best.
static uint32_t get_possible_bonus_kinds(RackTest *test, const Game *game) {
  const int mover = game_get_player_on_turn_index(game);
  uint32_t kinds = 0;
  if (count_rack_tiles(game, 1 - mover) == RACK_SIZE &&
      has_play_of_size(test, game, 1 - mover, RACK_SIZE)) {
    kinds |= UINT32_C(1) << BONUS_OPPONENT_THREATENS;
  }
  if (count_rack_tiles(game, mover) == RACK_SIZE &&
      has_play_of_size(test, game, mover, RACK_SIZE)) {
    kinds |= all_kinds(NUM_BONUS_KINDS) &
             ~((UINT32_C(1) << BONUS_OPPONENT_THREATENS) |
               (UINT32_C(1) << BONUS_MISSED_BY_ONE));
  }
  if (has_play_of_size(test, game, mover, RACK_SIZE - 1)) {
    kinds |= UINT32_C(1) << BONUS_MISSED_BY_ONE;
  }
  return kinds;
}

// At the same scores the game is won by a point with the bonus and lost without
// it, bonus_gain being what the bonus is worth.
static void check_bonus_wins(RackTest *test,
                             const RackTestPosition *solved_position,
                             const Solution *solution,
                             const Solution *no_bonus_solution,
                             int bonus_gain) {
  set_final_spread(test->game, solution, 1);
  set_final_spread(test->no_bonus_game, no_bonus_solution, 1 - bonus_gain);
  const Game *games[2] = {test->game, test->no_bonus_game};
  for (int game_idx = 0; game_idx < 2; game_idx++) {
    EndgameArgs args;
    fill_solver_args(test, games[game_idx], MAX_SEARCH_DEPTH,
                     SOLVER_VARIANT_DEFAULT, &args);
    args.first_win = true;
    run_solver(test, &args);
    const int expected = game_idx == 0 ? 1 : -1;
    const int sign = sign_of(get_solved_spread(test, games[game_idx]));
    if (sign != expected) {
      const RackTestPosition position =
          name_solve(test, games[game_idx], solved_position, "first win",
                     MAX_SEARCH_DEPTH);
      report_failed_position(test, &position, "sign of the game the bonus wins",
                             expected, sign);
    }
  }
}

static void test_bonus_plays(RackTest *test) {
  test->kinds = (KindCounts){.names = BONUS_KIND_NAMES,
                             .num_kinds = NUM_BONUS_KINDS,
                             .required = all_kinds(NUM_BONUS_KINDS),
                             .wanted = 3 * test->options.scale};
  uint64_t game_number = test->options.seed;
  int deals_left = 0;
  while (needs_kinds(&test->kinds, test->kinds.required)) {
    if (deals_left == 0) {
      take_next_game(test, &game_number);
      if (!self_play_to_endgame(test, game_number, NULL)) {
        continue;
      }
      deals_left = BONUS_DEALS_PER_GAME;
    }
    deals_left--;
    RackTestPosition position;
    if (!deal_bonus_position(test, test->self_play_game, &position)) {
      continue;
    }
    load_position(test->game, &position);
    const uint32_t possible_kinds = get_possible_bonus_kinds(test, test->game);
    Solution solution;
    if (!needs_kinds(&test->kinds, possible_kinds) ||
        !solve_found_position(test, &position, &solution)) {
      continue;
    }
    check_next_variant(test, &position, &solution);
    uint32_t kinds =
        classify_bonus_play(&solution.line.moves[0]) |
        (possible_kinds & (UINT32_C(1) << BONUS_OPPONENT_THREATENS));
    // Without the bonus.
    load_position(test->no_bonus_game, &position);
    Solution no_bonus_solution;
    if (!solve_by_brute_force(test, test->no_bonus_game, &no_bonus_solution)) {
      test->totals.too_big++;
      continue;
    }
    Move same_move = solution.line.moves[0];
    if (move_get_tiles_played(&same_move) == RACK_SIZE) {
      move_set_score(&same_move, move_get_score(&same_move) -
                                     int_to_equity(DEFAULT_BINGO_BONUS));
    }
    if (!brute_move_reaches(test->brute, 0, &same_move,
                            no_bonus_solution.value)) {
      kinds |= UINT32_C(1) << BONUS_CHANGES_THE_MOVE;
    }
    const int bonus_gain =
        equity_to_int(solution.value - no_bonus_solution.value);
    if (bonus_gain >= 2) {
      kinds |= UINT32_C(1) << BONUS_CHANGES_THE_WINNER;
    }
    if (!needs_kinds(&test->kinds, kinds)) {
      continue;
    }
    count_kinds(&test->kinds, kinds);
    check_play_bonuses(test, &position);
    check_solver(test, test->no_bonus_game, &position, &no_bonus_solution,
                 MAX_SEARCH_DEPTH, SOLVER_VARIANT_DEFAULT);
    const bool finished = solve_and_check(test, &position, &solution);
    assert(finished);
    check_reported_lines(test, test->game, &position);
    if (bonus_gain >= 2) {
      check_bonus_wins(test, &position, &solution, &no_bonus_solution,
                       bonus_gain);
    }
  }
  report_kinds("bonus plays", &test->kinds);
  report_group(test, "bonus plays", test->kinds.wanted);
}

// ---------------------------------------------------------------------------
// The same position, asked in other ways.
// ---------------------------------------------------------------------------

typedef enum {
  SMALL_POSITION_ANY,
  // The player on turn and the opponent each hold a stuck tile.
  SMALL_POSITION_STUCK,
  // The player on turn holds a full rack, mostly of stuck tiles, and the
  // opponent a stuck tile.
  SMALL_POSITION_FULL_RACK,
} small_position_t;

// Deals a position of this kind that needs little searching from the game with
// this number. Returns false if it can't be done with it.
static bool find_small_position(RackTest *test, uint64_t game_number,
                                small_position_t kind,
                                RackTestPosition *position) {
  if (kind != SMALL_POSITION_ANY) {
    MachineLetter stuck_tiles[MAX_UNSEEN_TILES];
    int num_stuck = 0;
    int num_unseen = 0;
    if (!play_stuck_game(test, game_number, stuck_tiles, &num_stuck,
                         &num_unseen)) {
      return false;
    }
    StuckDeal deal = {0};
    if (kind == SMALL_POSITION_STUCK) {
      deal = choose_stuck_deal(test, STUCK_SETUP, num_stuck);
    } else {
      deal.other_stuck = 1;
      // Up to three tiles that can go on their own, as few as there can be.
      const int num_to_free = RACK_SIZE - (num_stuck - deal.other_stuck);
      deal.mover_free = num_to_free > 1 ? num_to_free : 1;
      deal.mover_stuck = RACK_SIZE - deal.mover_free;
      if (deal.mover_free > SMALL_RACK_SIZE) {
        return false;
      }
    }
    return deal_stuck_position(test, test->self_play_game, &deal, stuck_tiles,
                               num_stuck, num_unseen, position);
  }
  if (!self_play_to_endgame(test, game_number, NULL)) {
    return false;
  }
  MachineLetter tiles[MAX_UNSEEN_TILES];
  const int num_tiles =
      shuffle_unseen_tiles(test, test->self_play_game, NULL, tiles);
  const int num_mover_tiles = 1 + (int)random_below(test, SMALL_RACK_SIZE);
  const int num_other_tiles = 1 + (int)random_below(test, 2);
  if (num_mover_tiles + num_other_tiles > num_tiles) {
    return false;
  }
  make_position(test, test->self_play_game, (int)random_below(test, 2), tiles,
                num_mover_tiles, tiles + num_mover_tiles, num_other_tiles,
                position);
  return true;
}

// The memo and alpha-beta must not change what the brute force finds. Returns
// false if it can't do the position without them, or there is next to nothing
// in it to check.
static bool check_brute_shortcuts(RackTest *test, const Game *game,
                                  const RackTestPosition *position) {
  BruteForce *brute = test->brute;
  brute->uses_memo = false;
  brute->uses_alpha_beta = false;
  brute_set_root(brute, game, /*two_passes_end=*/true, PLAIN_SEARCH_NODES);
  const Equity plain_value = brute_value(brute, 0);
  const bool plain_finished =
      !brute->gave_up && brute->nodes >= PLAIN_SEARCH_MIN_NODES;
  for (int settings = 1; settings < 4 && plain_finished; settings++) {
    brute->uses_memo = (settings & 1) != 0;
    brute->uses_alpha_beta = (settings & 2) != 0;
    brute_set_root(brute, game, /*two_passes_end=*/true, PLAIN_SEARCH_NODES);
    const Equity value = brute_value(brute, 0);
    assert(!brute->gave_up);
    if (value != plain_value) {
      report_failed_position(test, position, "brute force with shortcuts",
                             equity_to_int(plain_value), equity_to_int(value));
    }
  }
  brute->uses_memo = true;
  brute->uses_alpha_beta = true;
  return plain_finished;
}

// Two passes ending the game rather than MAX_SCORELESS_TURNS must not change
// what the brute force finds. That is what lets the solver, which plays that
// way, speak for the real game: from any number of scoreless turns so far, a
// player who would rather end the game than play can do it as well by the one
// rule as by the other.
static void check_scoreless_rule(RackTest *test, const Game *game,
                                 const RackTestPosition *position,
                                 const Solution *solution) {
  BruteForce *brute = test->brute;
  brute_set_root(brute, game, /*two_passes_end=*/false, BRUTE_NODE_ROOM);
  const Equity game_rules_value = brute_value(brute, 0);
  if (brute->gave_up) {
    test->totals.unfinished_checks++;
  } else if (solution->value != game_rules_value) {
    report_failed_position(test, position, "value when two passes end the game",
                           equity_to_int(game_rules_value),
                           equity_to_int(solution->value));
  }
}

static void test_brute_force(RackTest *test) {
  const small_position_t wanted_kinds[] = {
      SMALL_POSITION_STUCK, SMALL_POSITION_ANY, SMALL_POSITION_STUCK,
      SMALL_POSITION_FULL_RACK};
  const int num_wanted_kinds =
      (int)(sizeof(wanted_kinds) / sizeof(wanted_kinds[0]));
  const int wanted = 2 * num_wanted_kinds * test->options.scale;
  int found = 0;
  int num_with_passes = 0;
  uint64_t game_number = test->options.seed;
  while (found < wanted) {
    take_next_game(test, &game_number);
    const small_position_t kind = wanted_kinds[found % num_wanted_kinds];
    const bool wants_pass = kind == SMALL_POSITION_STUCK;
    RackTestPosition position;
    if (!find_small_position(test, game_number, kind, &position)) {
      continue;
    }
    load_position(test->game, &position);
    Solution solution;
    if (!check_brute_shortcuts(test, test->game, &position) ||
        !solve_found_position(test, &position, &solution) ||
        (wants_pass && solution.line.num_passes == 0)) {
      continue;
    }
    found++;
    num_with_passes += solution.line.num_passes > 0;
    check_generated_plays(test, test->game, &position);
    for (int scoreless = 0; scoreless < MAX_SCORELESS_TURNS; scoreless++) {
      game_set_consecutive_scoreless_turns(test->game, scoreless);
      write_position(test->game, &position);
      const bool finished = solve_by_brute_force(test, test->game, &solution);
      assert(finished);
      check_scoreless_rule(test, test->game, &position, &solution);
      const bool finished_again =
          solve_by_brute_force(test, test->game, &solution);
      assert(finished_again);
      count_position(test, test->game, &position, &solution);
      check_solver(test, test->game, &position, &solution, MAX_SEARCH_DEPTH,
                   SOLVER_VARIANT_DEFAULT);
    }
  }
  assert(test->totals.positions == found * MAX_SCORELESS_TURNS);
  assert(2 * num_with_passes >= found);
  assert(test->num_validated_plays > 0);
  assert(test->num_validated_drops > 0);
  printf("endgamerack brute force: %d generated plays and %d one-tile plays "
         "validated\n",
         test->num_validated_plays, test->num_validated_drops);
  report_group(test, "brute force", wanted / num_wanted_kinds);
}

// The position, loaded in test->game, must be worth the same with the board's
// rows and columns exchanged, and with the players.
static void check_position_turned(RackTest *test,
                                  const RackTestPosition *position,
                                  const Solution *solution) {
  const int node_limit = test->node_limit;
  test->node_limit = BRUTE_NODE_ROOM;
  // Players with their own lexica can't take each other's place.
  const int num_changes = has_two_lexica(test) ? 1 : 2;
  for (int change = 0; change < num_changes; change++) {
    RackTestPosition other_position;
    if (change == 0) {
      transpose_position(test->game, &other_position);
    } else {
      exchange_players(test, test->game, &other_position);
    }
    Solution other_solution;
    if (!solve_and_check(test, &other_position, &other_solution)) {
      test->totals.unfinished_checks++;
    } else if (other_solution.value != solution->value) {
      report_failed_position(test, &other_position,
                             change == 0 ? "value of the board transposed"
                                         : "value with players exchanged",
                             equity_to_int(solution->value),
                             equity_to_int(other_solution.value));
    }
    load_position(test->game, position);
  }
  test->node_limit = node_limit;
}

static void test_agreement(RackTest *test) {
  const small_position_t wanted_kinds[] = {
      SMALL_POSITION_STUCK, SMALL_POSITION_ANY, SMALL_POSITION_FULL_RACK};
  const int num_wanted_kinds =
      (int)(sizeof(wanted_kinds) / sizeof(wanted_kinds[0]));
  const int wanted = 2 * num_wanted_kinds * test->options.scale;
  int found = 0;
  uint64_t game_number = test->options.seed;
  assert(layout_is_symmetric(test->game));
  while (found < wanted) {
    take_next_game(test, &game_number);
    RackTestPosition position;
    Solution solution;
    if (!find_small_position(test, game_number,
                             wanted_kinds[found % num_wanted_kinds],
                             &position) ||
        !solve_found_position(test, &position, &solution) ||
        test->brute->nodes < AGREEMENT_MIN_NODES ||
        !check_depths(test, test->game, &position, &solution,
                      DEPTHS_NODE_LIMIT)) {
      continue;
    }
    found++;
    count_position(test, test->game, &position, &solution);
    const bool finished = solve_by_brute_force(test, test->game, &solution);
    assert(finished);
    for (int variant = 0; variant < NUM_SOLVER_VARIANTS; variant++) {
      check_solver(test, test->game, &position, &solution, MAX_SEARCH_DEPTH,
                   (solver_variant_t)variant);
    }
    check_position_turned(test, &position, &solution);
    check_played_moves(test, test->game, &position, &solution);
    check_windows(test, test->game, &position, &solution, MAX_SEARCH_DEPTH);
    load_position(test->game, &position);
    check_reported_lines(test, test->game, &position);
  }
  report_group(test, "agreement", wanted / num_wanted_kinds);
}

// ---------------------------------------------------------------------------
// Boards of one word. With so few plays the brute force needs little time, so
// thousands can be solved, and passes matter in many: the players' plays open
// more than they are worth.
// ---------------------------------------------------------------------------

typedef enum {
  WORD_BOARD_PASS_CHOSEN,
  // Both have plays and both pass: whoever plays first loses by it.
  WORD_BOARD_BOTH_CHOOSE_TO_PASS,
  WORD_BOARD_BLANK_IN_HAND,
  WORD_BOARD_STUCK_TILE,
  WORD_BOARD_TILES_ONE_BY_ONE,
  NUM_WORD_BOARD_KINDS,
} word_board_kind_t;

static const char *const WORD_BOARD_KIND_NAMES[NUM_WORD_BOARD_KINDS] = {
    "a pass chosen", "both passing with plays to make",       "a blank in hand",
    "a stuck tile",  "three tiles or more played one by one",
};

static uint32_t classify_word_board(const Game *game,
                                    const Solution *solution) {
  uint32_t kinds = 0;
  if (solution->line.num_chosen_passes > 0) {
    kinds |= UINT32_C(1) << WORD_BOARD_PASS_CHOSEN;
  }
  if (solution->line.num_last_chosen_passes == 2) {
    kinds |= UINT32_C(1) << WORD_BOARD_BOTH_CHOOSE_TO_PASS;
  }
  if (count_rack_blanks(game) > 0) {
    kinds |= UINT32_C(1) << WORD_BOARD_BLANK_IN_HAND;
  }
  if (solution->num_stuck[0] + solution->num_stuck[1] > 0) {
    kinds |= UINT32_C(1) << WORD_BOARD_STUCK_TILE;
  }
  if (solution->line.longest_one_tile_run >= SMALL_RACK_SIZE) {
    kinds |= UINT32_C(1) << WORD_BOARD_TILES_ONE_BY_ONE;
  }
  return kinds;
}

// Opens a game in self_play_game with a play of at most four tiles.
static bool open_with_short_word(RackTest *test, uint64_t game_number) {
  start_self_play(test, game_number, NULL);
  int num_moves = 0;
  Move *moves = brute_generate(test->brute, test->self_play_game, &num_moves);
  if (moves == NULL) {
    return false; // two blanks can have too many plays
  }
  const Move opening = moves[random_below(test, num_moves)];
  free(moves);
  if (move_get_type(&opening) != GAME_EVENT_TILE_PLACEMENT_MOVE ||
      move_get_tiles_played(&opening) > MAX_WORD_BOARD_LETTERS) {
    return false;
  }
  play_move(&opening, test->self_play_game, NULL);
  return true;
}

// Deals each player one to three of WORD_BOARD_TILES that are still in the bag
// of self_play_game, which stays as it is, or one of them a full rack.
static bool deal_word_board(RackTest *test, RackTestPosition *position) {
  const Game *board_game = test->self_play_game;
  const LetterDistribution *ld = game_get_ld(board_game);
  Rack dealt;
  rack_set_dist_size_and_reset(&dealt, ld_get_size(ld));
  MachineLetter tiles[2 * RACK_SIZE] = {0};
  int num_mover_tiles = 1 + (int)random_below(test, SMALL_RACK_SIZE);
  int num_other_tiles = 1 + (int)random_below(test, SMALL_RACK_SIZE);
  const int full_rack_draw = (int)random_below(test, FULL_RACK_DEAL_RARITY);
  if (full_rack_draw == 0) {
    num_mover_tiles = RACK_SIZE;
  } else if (full_rack_draw == 1) {
    num_other_tiles = RACK_SIZE;
  }
  const char *letters = WORD_BOARD_TILES;
  const int num_letters = (int)strlen(letters);
  for (int tile_idx = 0; tile_idx < num_mover_tiles + num_other_tiles;
       tile_idx++) {
    const char letter = letters[random_below(test, num_letters)];
    const MachineLetter ml =
        letter == '?' ? BLANK_MACHINE_LETTER : letter_to_tile(ld, letter);
    if (rack_get_letter(&dealt, ml) >=
        bag_get_letter(game_get_bag(board_game), ml)) {
      return false;
    }
    rack_add_letter(&dealt, ml);
    tiles[tile_idx] = ml;
  }
  make_position(test, board_game, (int)random_below(test, 2), tiles,
                num_mover_tiles, tiles + num_mover_tiles, num_other_tiles,
                position);
  return true;
}

static void test_word_boards(RackTest *test) {
  const int wanted_positions = WORD_BOARD_POSITIONS * test->options.scale;
  const int wanted_depth_checks = WORD_BOARD_DEPTH_CHECKS * test->options.scale;
  test->kinds = (KindCounts){.names = WORD_BOARD_KIND_NAMES,
                             .num_kinds = NUM_WORD_BOARD_KINDS,
                             .required = all_kinds(NUM_WORD_BOARD_KINDS),
                             .wanted = 2 * test->options.scale};
  int num_depth_checks = 0;
  uint64_t game_number = test->options.seed;
  while (test->totals.positions < wanted_positions ||
         num_depth_checks < wanted_depth_checks ||
         needs_kinds(&test->kinds, test->kinds.required)) {
    take_next_game(test, &game_number);
    if (!open_with_short_word(test, game_number)) {
      continue;
    }
    for (int deal_idx = 0; deal_idx < WORD_BOARD_DEALS; deal_idx++) {
      RackTestPosition position;
      Solution solution;
      if (!deal_word_board(test, &position) ||
          !solve_and_check(test, &position, &solution)) {
        continue;
      }
      count_kinds(&test->kinds, classify_word_board(test->game, &solution));
      // What a pass is worth depends on the scoreless turns before it, so the
      // positions where one is chosen are the likeliest to show them mixed up.
      if (solution.line.num_chosen_passes > 0 ||
          (num_depth_checks < wanted_depth_checks &&
           solution.line.num_moves >= 3)) {
        num_depth_checks += check_depths(test, test->game, &position, &solution,
                                         DEPTHS_NODE_LIMIT);
      }
    }
  }
  printf("endgamerack word boards: %d positions solved to every depth\n",
         num_depth_checks);
  report_kinds("word boards", &test->kinds);
  report_group(test, "word boards", test->kinds.wanted);
}

typedef enum {
  LEXICA_STUCK_TILE,
  LEXICA_PASS_CHOSEN,
  // The position is worth something else when each player has the other's
  // racks, turn and scores, but not the lexicon.
  LEXICA_MATTER,
  NUM_LEXICA_KINDS,
} lexica_kind_t;

static const char *const LEXICA_KIND_NAMES[NUM_LEXICA_KINDS] = {
    "a stuck tile",
    "a pass chosen",
    "another value for the players exchanged",
};

// Boards of one word for players who each have their own lexicon and know the
// other's. The endgame command, and all else that solves an endgame, asks for
// DUAL_LEXICON_MODE_IGNORANT instead, which gives both players player one's.
static void test_two_lexica(RackTest *test) {
  assert(has_two_lexica(test));
  const int wanted_positions = LEXICA_POSITIONS * test->options.scale;
  test->kinds = (KindCounts){.names = LEXICA_KIND_NAMES,
                             .num_kinds = NUM_LEXICA_KINDS,
                             .required = all_kinds(NUM_LEXICA_KINDS),
                             .wanted = 5 * test->options.scale};
  uint64_t game_number = test->options.seed;
  while (test->totals.positions < wanted_positions ||
         needs_kinds(&test->kinds, test->kinds.required)) {
    take_next_game(test, &game_number);
    if (!open_with_short_word(test, game_number)) {
      continue;
    }
    for (int deal_idx = 0; deal_idx < WORD_BOARD_DEALS; deal_idx++) {
      RackTestPosition position;
      Solution solution;
      if (!deal_word_board(test, &position) ||
          !solve_and_check(test, &position, &solution)) {
        continue;
      }
      uint32_t kinds = 0;
      if (solution.num_stuck[0] + solution.num_stuck[1] > 0) {
        kinds |= UINT32_C(1) << LEXICA_STUCK_TILE;
      }
      if (solution.line.num_chosen_passes > 0) {
        kinds |= UINT32_C(1) << LEXICA_PASS_CHOSEN;
      }
      RackTestPosition exchanged_position;
      exchange_players(test, test->game, &exchanged_position);
      load_position(test->game, &exchanged_position);
      Solution exchanged_solution;
      if (solve_by_brute_force(test, test->game, &exchanged_solution) &&
          exchanged_solution.value != solution.value) {
        kinds |= UINT32_C(1) << LEXICA_MATTER;
      }
      if (needs_kinds(&test->kinds, kinds)) {
        load_position(test->game, &position);
        check_played_moves(test, test->game, &position, &solution);
        check_windows(test, test->game, &position, &solution, MAX_SEARCH_DEPTH);
      }
      count_kinds(&test->kinds, kinds);
    }
  }
  report_kinds("two lexica", &test->kinds);
  report_group(test, "two lexica", 1);
}

// ---------------------------------------------------------------------------
// Full racks to shallow depths, which are too many to search to the end.
// ---------------------------------------------------------------------------

static void test_full_rack_depths(RackTest *test) {
  const int wanted = FULL_RACK_POSITIONS * test->options.scale;
  uint64_t game_number = test->options.seed;
  while (test->totals.positions < wanted) {
    take_next_game(test, &game_number);
    if (!self_play_to_endgame(test, game_number, NULL) ||
        count_rack_tiles(test->self_play_game, 0) < RACK_SIZE ||
        count_rack_tiles(test->self_play_game, 1) < RACK_SIZE) {
      continue;
    }
    // What the lists have wrong of whole-rack plays shows where the opponent
    // has one, as only the root's list is made from scratch.
    const int mover = game_get_player_on_turn_index(test->self_play_game);
    if (!has_play_of_size(test, test->self_play_game, 1 - mover, RACK_SIZE)) {
      continue;
    }
    test->totals.positions++;
    test->totals.full_racks++;
    RackTestPosition position;
    write_position(test->self_play_game, &position);
    load_position(test->game, &position);
    check_plays_with_wordmap(test, test->game, &position);
    check_incremental_depths(test, test->game, &position, FULL_RACK_MAX_DEPTH);
  }
  report_group(test, "full rack depths", wanted);
}

// ---------------------------------------------------------------------------
// Values that hold in every build.
// ---------------------------------------------------------------------------

// The brute force's values, in the build with RACK_SIZE 8. Most were printed by
// endgamerack:table=1 in it.
static const KnownPosition KNOWN_POSITIONS[] = {
    // Two whose value depends on telling a position after a pass from the same
    // one after a play, which few do. These don't come from the table.
    {15, 3, 0, 7,
     "15/15/15/15/15/15/15/5BOKE6/15/15/15/15/15/15/15 UWW/PPX 400/400 0"},
    {15, 3, 0, 2,
     "15/15/15/15/15/15/15/5VOWS6/15/15/15/15/15/15/15 HMV/IXY 400/400 0"},
    {15, 2, 0, 13,
     "15/15/15/15/15/15/15/4PELL7/4A10/4N10/3HA10/2TAX10/2UN11/2ID11/3S11 "
     "EI/CS 400/400 0"},
    {15, 2, 1, 15,
     "15/15/15/L14/O14/T5B8/T5H8/OF1ZUPAN7/1AGO2V8/1YAW2A8/2GI2N8/2EE11/2R12/"
     "15/15 IS/DG 400/400 0"},
    {15, 2, 0, 30,
     "5LUMINED3/1R2HO1ADYTA3/1EF1AI9/PLACER9/1EXON10/1V1O6R4/BAH7U4/"
     "INEQuITY2B4/1T4OE2AG3/5DETRITAL2/10OW3/11D2F/8CLASP1E/12IWI/6STOVAINES "
     "ER/J 400/400 0"},
    {15, 2, 1, 28,
     "15/1TOOTED8/6I8/6L8/6U8/6T8/6I8/6VOX6/6E8/15/15/15/15/15/15 C/HI 400/400 "
     "0"},
    {15, 3, 0, 8,
     "15/15/15/15/15/5V9/5I9/3MAAING6/3I11/3N11/3AH10/3TI10/3O11/3R11/3Y11 "
     "BJR/EN 400/400 0"},
    {15, 3, 1, 8,
     "15/15/15/15/15/15/15/BOLDNESs7/U2U11/R2V11/T2EW10/H2TA10/E3I10/N3F10/"
     "S2STIPULATE3 I/GIO 400/400 0"},
    {15, 3, 0, 50,
     "15/15/15/15/15/9Q5/9U5/7VROUW3/9A1A3/9D1T1C1/11E1O1/11R1O1/11DAE1/11OXY1/"
     "11G3 HIK/J 400/400 0"},
    {15, 3, 0, 47,
     "15/15/12W2/10GRAMP/12U2/12L2/4DROW4K2/7AgLOSSIA/5LOX7/15/15/15/15/15/15 "
     "DIO/Q 400/400 0"},
    {15, 4, 0, 12,
     "EVOKE1PROSATEUR/3I3I7/3DO2N7/3GU2G7/3ET2TE1p4/4P2OR1E4/4R2NA1A4/"
     "3DELVED1C4/4E3I1O4/3AN3ABA4/3AS3TOT4/3L3FETS4/3I1BALD6/1UNIFY1E7/"
     "bROSY2G7 ACMZ/EN 400/400 0"},
    {15, 4, 1, 20,
     "15/15/15/15/15/15/15/3FUSTY7/15/15/15/15/15/15/15 E/EMOU 400/400 0"},
    {15, 4, 0, 46,
     "15/15/15/15/4T10/4O10/4O10/fIXATING7/4H10/4I10/4E10/4R10/15/15/15 IIQR/V "
     "400/400 0"},
    {15, 4, 0, 46,
     "15/15/15/15/15/15/15/4JEFE7/4U10/4R10/3ZA10/3U11/3P11/3A11/3N11 ISSW/V "
     "400/400 0"},
    {15, 5, 1, -1,
     "15/15/15/5B9/5I9/5T9/5T9/3WAIFED6/5NYM7/5G9/15/15/15/15/15 AG/IIIPU "
     "400/400 0"},
    {15, 5, 1, 26,
     "15/11D3/11E3/11P3/11U3/11T3/11I3/7TWEEZING/11E3/15/15/15/15/15/15 "
     "L/AADMO 400/400 0"},
    {15, 5, 0, 35,
     "3C11/3A11/3V11/3E11/3AL10/3TI10/4B10/3KELTY7/4R10/4T10/4Y10/15/15/15/15 "
     "ABOSX/AQ 400/400 0"},
    {15, 5, 0, 46,
     "14J/13PO/4E6GEEK/4U2A1CHOWRY/4O2D2A2N1/4IF1O2Z4/5U1RE1E1V1D/5GRAVED1I1E/"
     "4EL1TET2A1R/1P2BY1I1HA1T1O/1R2B1TOWELLINg/FINDS2N2O1C1A/AS8O1A1T/UM12E/"
     "X13S LMNS?/IQ 400/400 0"},
    {15, 6, 1, 14,
     "15/15/15/15/10V4/10E4/6TOYER4/7EARTHMAN/10I1U2/10G1J2/10O1I2/12K2/12S2/"
     "15/15 N/AADEOW 400/400 0"},
    {15, 6, 1, -10,
     "7U3ZIPS/5JANE2O3/6MIDwINTER/7Q3D3/7U2DA3/7E2R3W/4A1EL2A3I/4BEVY2G3F/"
     "4A1O3O1R1I/4Y1EThANOATE/4A5I1W2/7NOUSLING/2DOREE3E1N2/3MORRICES4/OLPAE10 "
     "H/BHITTX 400/400 0"},
    {15, 6, 0, 3,
     "15/15/15/15/15/15/15/3FOETOR6/4V10/4E10/4R10/4D10/4U10/4B10/15 ADIINN/CE "
     "400/400 0"},
    {15, 6, 1, 39,
     "IBIS11/3A11/3L11/3A11/3D11/3A11/3N11/2AGOUTA7/3S11/15/15/15/15/15/15 "
     "Q?/ABEHIM 400/400 0"},
    {15, 7, 1, 14,
     "15/15/15/15/15/15/6EYE6/6WOX6/15/15/15/15/15/15/15 EM/EHLRRUZ 400/400 0"},
    {15, 7, 0, 18,
     "3VITREUM5/3A3ATALAYA1/3T4EROSE2/3UR6SWIM/4E10/4C10/4O9B/3FUNDI6I/"
     "4n2FEEDLOTS/4T9H/4A8YO/3PLOTZ5OP/7I5K1/7N5E1/AbERRANCE1OXIDE ABEHJNW/IN "
     "400/400 0"},
    {15, 7, 0, 11,
     "15/15/15/4N10/4E10/4U10/4R10/3WORDY7/4c10/4O10/4E10/4L10/15/15/15 "
     "AEGIMOU/IV 400/400 0"},
    {15, 7, 1, 14,
     "3WHEFT7/3I11/3G11/3AD10/3NE10/4P10/4R1Q8/3NIDUS7/4V1A8/4I10/4N10/4g10/15/"
     "15/15 AV/AHILOOR 400/400 0"},
    {15, 8, 0, 40,
     "15/15/15/15/15/7DOZIER2/4INIA1OTTER1/3LOOTEN6/15/15/15/15/15/15/15 "
     "HIINRSUW/S 400/400 0"},
    {15, 8, 1, 3,
     "15/15/15/15/15/15/15/7AKEE4/15/15/15/15/15/15/15 EN/ABMOOOOT 400/400 0"},
    {15, 8, 1, 38,
     "3Q3A7/2EA3E7/2XI3R7/2ODA2I7/4G2A7/4R2L7/4O2L7/3ZLOTY7/4o10/4G10/4I10/"
     "4C10/15/15/15 SV/ACDELNPY 400/400 0"},
    {15, 8, 0, -5,
     "15/15/15/15/15/15/2D12/1ROWBOAT7/2X12/2I12/2N12/2G12/15/15/15 "
     "AEEJLMQT/CH 400/400 0"},
    // The best play places all eight tiles, the last of them a blank.
    {15, 8, 0, 47,
     "15/13V1/2J7V2E1/2O6LAD1I1/2WOP4AXE1NO/3UH4R1N1YU/3TA4N1I2t/3PREFABS1AT1L/"
     "3UM1YAE2LI1I/3TEF4Q1G1E/4DO4ASH1R/5R4TETES/11MEG1/11ERE1/7GLOZE1R1 "
     "IIKNNTW?/C 400/400 0"},
    {15, 8, 1, 31,
     "15/15/15/15/15/15/15/3VULGAR6/15/15/15/15/15/15/15 X/IIKLNNT? 400/400 0"},
    {21, 2, 0, 5,
     "21/21/21/21/21/21/21/21/21/21/8OUTWEED6/21/21/21/21/21/21/21/21/21/21 "
     "IR/? 400/400 0"},
    {21, 2, 1, 42,
     "21/21/21/21/21/17V3/17E3/13ENTENDER/17E3/13RIOTRY2/10ALOED2Y3/21/21/21/"
     "21/21/21/21/21/21/21 Q/NX 400/400 0"},
    {21, 3, 1, 45,
     "21/21/21/21/21/21/21/21/21/3T17/3H1WHAMMO10/2MOMOIR13/ACARI16/3N17/3T17/"
     "3R17/3E17/3E17/21/21/21 ZZ/PTX 400/400 0"},
    {21, 3, 1, 53,
     "8U12/8NO11/2REAK2MU11/3aMORTIZe10/7EXO11/7R13/7R13/7E13/7n13/7E13/"
     "6FLONG10/7Y13/21/21/21/21/21/21/21/21/21 V/HOP 400/400 0"},
    {21, 4, 1, 12,
     "Q2DO16/U1YEX7P8/A1EN5ABVOLT3S2/I1ST6L1U5T2/RUT7ERF2V1TE2/1NY7EE3U1OR2/"
     "1T1W6PA3M1LA2/PA1A2GRASSLaNDS1eN2/OX1L7I5RE2/O1BE3G3S5AS2/"
     "T1ID2HOGTIED4T3/E1T4W3R5ET2/RECCY2N3S6R2/S1HO3M10I2/3Z2BEGEM6JO2/"
     "2FINNAN9AL2/3E8VAROOmED1/3DIsATTUNE1Z3BI2/4OH3HADJI3ON2/12UNARY4/"
     "6CONTENDER1OCKER EM/AFGW 400/400 0"},
    {21, 4, 1, 18,
     "21/21/21/21/21/21/3QUOIT13/5UNRENEWED7/7I13/7N13/6BOULT10/7D13/7A13/7L13/"
     "21/21/21/21/21/21/21 CS/AIJN 400/400 0"},
    {21, 5, 0, 14,
     "21/21/7LEAFED8/10I10/10F10/7C1QI10/7ANI11/7SO12/7EX12/7M13/6GAPPED9/7T13/"
     "7E13/7D13/21/21/21/21/21/21/21 BEFUV/L 400/400 0"},
    {21, 5, 1, 60,
     "21/21/21/21/21/21/21/9G11/8ZA11/8ED11/7BAJU10/9E11/21/21/21/21/21/21/21/"
     "21/21 Z/EIMOS 400/400 0"},
    {21, 6, 0, 16,
     "21/21/21/21/21/21/21/21/21/21/7PFFT10/7E13/7N13/7M13/7E13/2HODMEN13/3R17/"
     "3I17/3F17/1VIEW16/3X17 FORSUW/E 400/400 0"},
    {21, 6, 0, 42,
     "21/21/15T5/10A4WINERY/10U4Y5/10T4E5/10O4R5/7CERCARIAE5/10A10/10D10/"
     "3mONGEESE10/21/21/21/21/21/21/21/21/21/21 EHRRTW/CG 400/400 0"},
    {21, 7, 1, 6,
     "21/21/21/21/21/21/19V1/19IS/18JAK/18U1I/10ALbACORES1P/18T2/11INAUDIbLY1/"
     "18E2/21/21/21/21/21/21/21 N/BFFHHIM 400/400 0"},
    {21, 7, 1, 4,
     "21/21/21/21/21/21/21/13s7/13Q7/13U7/10URBIA6/13D7/13G7/13EMPRIZES/21/21/"
     "21/21/21/21/21 CH/AAOPQXY 400/400 0"},
    {21, 8, 0, 25,
     "21/21/21/21/21/21/21/21/21/7R13/6VENOM10/7S13/7U13/7L13/7T13/7A13/7N13/"
     "7T13/5FASTI11/21/21 DIJRSSUZ/O 400/400 0"},
    {21, 8, 0, 7,
     "21/21/21/21/21/21/21/21/21/10JOT8/9VAX9/21/21/21/21/21/21/21/21/21/21 "
     "DHLOORSW/OX 400/400 0"},
    // And here.
    {21, 8, 0, 32,
     "21/21/21/21/21/21/21/21/21/9FERBAM6/10TEARY6/21/21/21/21/21/21/21/21/21/"
     "21 CCLRUUY?/K 400/400 0"},
};

static void test_known_positions(RackTest *test) {
  const int num_known =
      (int)(sizeof(KNOWN_POSITIONS) / sizeof(KNOWN_POSITIONS[0]));
  int num_checked = 0;
  for (int known_idx = 0; known_idx < num_known; known_idx++) {
    const KnownPosition *known = &KNOWN_POSITIONS[known_idx];
    if (known->board_dim != BOARD_DIM || known->num_tiles > RACK_SIZE) {
      continue;
    }
    num_checked++;
    check_known_position(test, known, known->cgp, 1, 0);
  }
  assert(num_checked >= MIN_KNOWN_POSITIONS);
  report_group(test, "known positions", MIN_KNOWN_POSITIONS);
}

// Prints `num_each` positions of each kind for KNOWN_POSITIONS: for each number
// of tiles from 2 to RACK_SIZE, some with no tile stuck and some with one.
static void print_known_positions(RackTest *test, int num_each) {
  uint64_t game_number = test->options.seed;
  for (int num_tiles = 2; num_tiles <= RACK_SIZE; num_tiles++) {
    for (int has_stuck_tile = 0; has_stuck_tile < 2; has_stuck_tile++) {
      int found = 0;
      while (found < num_each) {
        take_next_game(test, &game_number);
        MachineLetter tiles[MAX_UNSEEN_TILES];
        int num_stuck = 0;
        int num_unseen = 0;
        if (!play_stuck_game(test, game_number, tiles, &num_stuck,
                             &num_unseen)) {
          continue;
        }
        const StuckDeal deal = {
            .mover_free = num_tiles,
            .other_stuck = has_stuck_tile,
            .other_free = 1 + (int)random_below(test, 2) - has_stuck_tile,
        };
        RackTestPosition position;
        if (!deal_stuck_position(test, test->self_play_game, &deal, tiles,
                                 num_stuck, num_unseen, &position)) {
          continue;
        }
        load_position(test->no_bonus_game, &position);
        Solution solution;
        if (!solve_by_brute_force(test, test->no_bonus_game, &solution) ||
            test->brute->nodes < num_tiles * num_tiles) {
          continue;
        }
        found++;
        printf("    {%d, %d, %d, %d,\n     \"%s\"},\n", BOARD_DIM, num_tiles,
               position.player_on_turn, equity_to_int(solution.value),
               position.cgp);
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Running them.
// ---------------------------------------------------------------------------

static Config *create_rack_test_config(const RackTestOptions *options,
                                       const char *settings) {
  char *command = get_formatted_string(
      "set -l1 %s -l2 %s -s1 equity -s2 equity -r1 all -r2 all -numplays 1 %s",
      options->lexica[0], options->lexica[1], settings);
  Config *config = config_create_or_die(command);
  free(command);
  return config;
}

// Wordmaps are made for boards of 15, and not for every lexicon. Those of the
// groups' lexica must be there.
static bool have_wordmaps(const RackTestOptions *options) {
  // These are compile-time constants, which can be the same literal.
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM != DEFAULT_BOARD_DIM) {
    return false;
  }
  bool have_all = true;
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    const char *lexicon = options->lexica[player_idx];
    ErrorStack *error_stack = error_stack_create();
    char *filename = data_filepaths_get_readable_filename(
        DEFAULT_TEST_DATA_PATH, lexicon, DATA_FILEPATH_TYPE_WORDMAP,
        error_stack);
    const bool is_found = error_stack_is_empty(error_stack);
    free(filename);
    error_stack_destroy(error_stack);
    assert(is_found || !strings_equal(lexicon, DEFAULT_RACK_TEST_LEXICON));
    have_all = have_all && is_found;
  }
  return have_all;
}

// A test for the group of this name, or for a single position if it is NULL.
static RackTest *rack_test_create(const RackTestOptions *options,
                                  const char *group_name) {
  RackTest *test = calloc_or_die(1, sizeof(RackTest));
  test->options = *options;
  test->group_name = group_name;
  // The solver warns of stuck tiles in each solve, and the tables of their
  // size.
  log_set_level(LOG_FATAL);
  test->config = create_rack_test_config(options, "-wmp false");
  test->no_bonus_config = create_rack_test_config(options, "-wmp false -bb 0");
  if (have_wordmaps(options)) {
    test->wordmap_config = create_rack_test_config(options, "-wmp true");
    test->wordmap_game = config_game_create(test->wordmap_config);
  }
  test->game = config_game_create(test->config);
  // The solver must take every rack, whatever RACK_SIZE is.
  assert(endgame_supports_racks(test->game));
  test->scratch_game = config_game_create(test->config);
  test->self_play_game = config_game_create(test->config);
  test->drop_game = config_game_create(test->config);
  test->no_bonus_game = config_game_create(test->no_bonus_config);
  test->best_move_list = move_list_create(1);
  test->prng = prng_create(options->seed);
  test->brute = brute_create();
  test->results = endgame_results_create();
  test->table =
      transposition_table_create_with_minimum(0, RACK_TEST_TABLE_POWER);
  test->tiny_table =
      transposition_table_create_with_minimum(0, RACK_TEST_TINY_TABLE_POWER);
  test->kept_table =
      transposition_table_create_with_minimum(0, RACK_TEST_TABLE_POWER);
  test->node_limit = options->node_limit;
  return test;
}

static void rack_test_destroy(RackTest *test) {
  endgame_ctx_destroy(test->endgame_ctx);
  transposition_table_destroy(test->kept_table);
  transposition_table_destroy(test->tiny_table);
  transposition_table_destroy(test->table);
  endgame_results_destroy(test->results);
  brute_destroy(test->brute);
  prng_destroy(test->prng);
  move_list_destroy(test->best_move_list);
  game_destroy(test->wordmap_game);
  game_destroy(test->no_bonus_game);
  game_destroy(test->drop_game);
  game_destroy(test->self_play_game);
  game_destroy(test->scratch_game);
  game_destroy(test->game);
  config_destroy(test->wordmap_config);
  config_destroy(test->no_bonus_config);
  config_destroy(test->config);
  free(test);
  log_set_level(LOG_WARN);
}

// The groups, by the names a spec gives them.
typedef struct RackTestGroup {
  const char *name;
  void (*run)(RackTest *test);
  // The players' lexica, or NULL for those of the options.
  const char *lexica[2];
} RackTestGroup;

static const RackTestGroup RACK_TEST_GROUPS[] = {
    {"brute", test_brute_force, {NULL, NULL}},
    {"shapes", test_rack_shapes, {NULL, NULL}},
    {"polish", test_polish_shapes, {"OSPS49", "OSPS49"}},
    {"stuck", test_stuck_tiles, {NULL, NULL}},
    {"bonus", test_bonus_plays, {NULL, NULL}},
    {"agree", test_agreement, {NULL, NULL}},
    {"words", test_word_boards, {NULL, NULL}},
    {"lexica", test_two_lexica, {"CSW21", "NWL23"}},
    {"fullracks", test_full_rack_depths, {NULL, NULL}},
    {"known", test_known_positions, {NULL, NULL}},
};

static const RackTestOptions DEFAULT_RACK_TEST_OPTIONS = {
    .seed = 1,
    .scale = 1,
    .node_limit = 2500,
    .lexica = {DEFAULT_RACK_TEST_LEXICON, DEFAULT_RACK_TEST_LEXICON}};

static void run_rack_test_groups(const RackTestOptions *options,
                                 const char *only_group) {
  const int num_groups =
      (int)(sizeof(RACK_TEST_GROUPS) / sizeof(RACK_TEST_GROUPS[0]));
  bool any_ran = false;
  for (int group_idx = 0; group_idx < num_groups; group_idx++) {
    const RackTestGroup *group = &RACK_TEST_GROUPS[group_idx];
    if (only_group != NULL && !strings_equal(only_group, group->name)) {
      continue;
    }
    // Each group starts afresh, so that it is the same run alone.
    RackTestOptions group_options = *options;
    if (group->lexica[0] != NULL) {
      group_options.lexica[0] = group->lexica[0];
      group_options.lexica[1] = group->lexica[1];
    }
    RackTest *test = rack_test_create(&group_options, group->name);
    group->run(test);
    rack_test_destroy(test);
    any_ran = true;
  }
  assert(any_ran);
}

void test_endgame_rack(void) {
  run_rack_test_groups(&DEFAULT_RACK_TEST_OPTIONS, NULL);
}

void test_endgame_rack_long(void) {
  RackTestOptions options = DEFAULT_RACK_TEST_OPTIONS;
  options.seed = 1000000;
  options.scale = 20;
  options.node_limit = 30000;
  run_rack_test_groups(&options, NULL);
}

// Makes each check of the groups that fits the position, in a game with the
// bonus or without it, and prints what the best play is. Returns false if the
// brute force can't finish, which leaves few of them.
static bool check_one_position(RackTest *test, const Game *game,
                               const RackTestPosition *position,
                               Solution *solution) {
  const char *bonus = game == test->game ? "with the bonus" : "without it";
  check_generated_plays(test, game, position);
  if (!solve_by_brute_force(test, game, solution)) {
    printf("too big for the brute force %s: only the plays, shallow solves and "
           "the lines reported are checked\n",
           bonus);
    check_plays_with_wordmap(test, game, position);
    check_incremental_depths(test, game, position, FULL_RACK_MAX_DEPTH);
    check_reported_lines(test, game, position);
    return false;
  }
  StringBuilder *builder = string_builder_create();
  for (int ply = 0; ply < solution->line.num_moves; ply++) {
    string_builder_add_string(builder, ply == 0 ? "" : ", ");
    string_builder_add_move(builder, game_get_board(test->brute->games[ply]),
                            &solution->line.moves[ply], game_get_ld(game),
                            true);
  }
  printf("value %s %d in %d nodes: %s\n", bonus, equity_to_int(solution->value),
         test->brute->nodes, string_builder_peek(builder));
  string_builder_destroy(builder);
  count_position(test, game, position, solution);
  for (int variant = 0; variant < NUM_SOLVER_VARIANTS; variant++) {
    check_solver(test, game, position, solution, MAX_SEARCH_DEPTH,
                 (solver_variant_t)variant);
  }
  check_brute_shortcuts(test, game, position);
  check_scoreless_rule(test, game, position, solution);
  check_played_moves(test, game, position, solution);
  check_reported_lines(test, game, position);
  if (!check_depths(test, game, position, solution, BRUTE_NODE_ROOM)) {
    printf("too big to bound the values of every depth %s\n", bonus);
    check_incremental_depths(test, game, position, FULL_RACK_MAX_DEPTH);
  }
  return true;
}

// Checks one position in every way, to repeat what a group found in it.
static void run_rack_test_position(const RackTestOptions *options,
                                   const RackTestPosition *position) {
  RackTest *test = rack_test_create(options, NULL);
  test->node_limit = BRUTE_NODE_ROOM;
  const Game *const games[2] = {test->game, test->no_bonus_game};
  Solution solutions[2];
  bool finished = true;
  load_position(test->game, position);
  load_position(test->no_bonus_game, position);
  for (int game_idx = 0; game_idx < 2; game_idx++) {
    finished = check_one_position(test, games[game_idx], position,
                                  &solutions[game_idx]) &&
               finished;
  }
  check_play_bonuses(test, position);
  if (finished) {
    check_position_turned(test, position, &solutions[0]);
    const int bonus_gain =
        equity_to_int(solutions[0].value - solutions[1].value);
    if (bonus_gain >= 2) {
      check_bonus_wins(test, position, &solutions[0], &solutions[1],
                       bonus_gain);
    }
    for (int game_idx = 0; game_idx < 2; game_idx++) {
      check_windows(test, games[game_idx], position, &solutions[game_idx],
                    MAX_SEARCH_DEPTH);
    }
  }
  report_group(test, "position", 0);
  rack_test_destroy(test);
}

static int spec_int(const char *item) {
  ErrorStack *error_stack = error_stack_create();
  const int value = string_to_int(strchr(item, '=') + 1, error_stack);
  if (!error_stack_is_empty(error_stack)) {
    log_fatal("endgamerack: not a number in '%s'", item);
  }
  error_stack_destroy(error_stack);
  return value;
}

// The keys of a spec:
//   group   the only group to run: brute, shapes, polish, stuck, bonus, agree,
//           words, lexica, fullracks or known
//   seed    where the games and the deals start (default 1)
//   scale   multiplies the positions each group wants (default 1)
//   nodes   the brute force's most nodes for a position (default 2500)
//   cgp     check this position instead, whose missing tiles are nowhere, in
//           every way the groups check theirs
//   turn    the player on turn in cgp, 1 (the default) or 2
//   l1, l2  the players' lexica (default CSW21), which the groups that need
//           others than the default don't take
//   table   print so many rows of each kind for KNOWN_POSITIONS instead
void endgame_rack_run_spec(const char *spec) {
  StringSplitter *items = split_string(spec, ',', true);
  const char *only_group = NULL;
  const char *cgp = NULL;
  int num_table_rows = 0;
  RackTestPosition position = {.player_on_turn = 0};
  RackTestOptions options = DEFAULT_RACK_TEST_OPTIONS;
  const int num_items = string_splitter_get_number_of_items(items);
  for (int item_idx = 0; item_idx < num_items; item_idx++) {
    const char *item = string_splitter_get_item(items, item_idx);
    if (has_prefix("group=", item)) {
      only_group = strchr(item, '=') + 1;
    } else if (has_prefix("cgp=", item)) {
      cgp = strchr(item, '=') + 1;
    } else if (has_prefix("seed=", item)) {
      options.seed = (uint64_t)spec_int(item);
    } else if (has_prefix("scale=", item)) {
      options.scale = spec_int(item);
    } else if (has_prefix("nodes=", item)) {
      options.node_limit = spec_int(item);
      if (options.node_limit > BRUTE_NODE_ROOM) {
        options.node_limit = BRUTE_NODE_ROOM;
      }
    } else if (has_prefix("l1=", item)) {
      options.lexica[0] = strchr(item, '=') + 1;
    } else if (has_prefix("l2=", item)) {
      options.lexica[1] = strchr(item, '=') + 1;
    } else if (has_prefix("table=", item)) {
      num_table_rows = spec_int(item);
    } else if (has_prefix("turn=", item)) {
      position.player_on_turn = spec_int(item) - 1;
    } else {
      log_fatal("unrecognized endgamerack key in '%s'", item);
    }
  }
  if (num_table_rows > 0) {
    RackTest *test = rack_test_create(&options, "table");
    print_known_positions(test, num_table_rows);
    rack_test_destroy(test);
  } else if (cgp != NULL) {
    (void)snprintf(position.cgp, sizeof(position.cgp), "%s", cgp);
    run_rack_test_position(&options, &position);
  } else {
    run_rack_test_groups(&options, only_group);
  }
  string_splitter_destroy(items);
}
