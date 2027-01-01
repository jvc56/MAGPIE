#include "rollout_wmp_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/bit_rack.h"
#include "../src/ent/dictionary_word.h"
#include "../src/ent/game.h"
#include "../src/ent/kwg.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/wmp.h"
#include "../src/ent/wmp_filter_view.h"
#include "../src/ent/words.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/move_gen_base.h"
#include "../src/impl/rack_draw.h"
#include "../src/impl/rollout_wmp.h"
#include "../src/impl/simmer.h"
#include "../src/impl/word_prune.h"
#include "../src/util/io_util.h"
#include "test_constants.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Left out of a big build: see big_left_out_tests.c.
#ifndef MAGPIE_BIG

enum {
  // More plays than any position has.
  ROLLOUT_WMP_TEST_MAX_PLAYS = 200000,
  // The candidates a view is made for.
  ROLLOUT_WMP_TEST_CANDIDATES = 10,
  // Each position's games of random plays to the end, and the random racks
  // tried before each play.
  ROLLOUT_WMP_TEST_PLAYOUTS = 4,
  ROLLOUT_WMP_TEST_RACKS = 3,
  // The seeds searched for a position with a wanted number of unseen blanks.
  ROLLOUT_WMP_TEST_MAX_SEEDS = 2000,
  // Of the racks of a wordmap that make none of a view's words, the most the
  // view may let through, in percent. A filter of 16 bits a key with two set
  // lets through under 2.
  ROLLOUT_WMP_TEST_MAX_PASS_PERCENT = 4,
};

// A sim long enough that a view pays wherever one can.
#define ROLLOUT_WMP_TEST_LONG_SIM 1000000000ULL

typedef struct RolloutWmpTestPosition {
  int bag_tiles;
  int unseen_blanks;
} RolloutWmpTestPosition;

static const RolloutWmpTestPosition rollout_wmp_test_positions[] = {
    {12, 0}, {11, 1}, {9, 0}, {7, 1}, {4, 0}, {3, 1}, {1, 0}, {0, 0}, {0, 1},
};

static int count_unseen_blanks(const Game *game) {
  int unseen_blanks = bag_get_letter(game_get_bag(game), BLANK_MACHINE_LETTER);
  for (int player_index = 0; player_index < 2; player_index++) {
    unseen_blanks +=
        rack_get_letter(player_get_rack(game_get_player(game, player_index)),
                        BLANK_MACHINE_LETTER);
  }
  return unseen_blanks;
}

// Plays static games from seed on until one reaches the position: at most its
// bag_tiles tiles in the bag, but not an empty one unless that is 0, and its
// unseen blanks. Returns the seed.
static uint64_t play_to_position(Game *game, MoveList *best_play,
                                 const RolloutWmpTestPosition *position,
                                 uint64_t seed) {
  for (int seed_idx = 0; seed_idx < ROLLOUT_WMP_TEST_MAX_SEEDS; seed_idx++) {
    game_reset(game);
    game_seed(game, seed);
    draw_starting_racks(game);
    while (!game_over(game) &&
           bag_get_letters(game_get_bag(game)) > position->bag_tiles) {
      play_move(get_top_equity_move(game, best_play), game, NULL);
    }
    if (!game_over(game) &&
        bag_is_empty(game_get_bag(game)) == (position->bag_tiles == 0) &&
        count_unseen_blanks(game) == position->unseen_blanks) {
      return seed;
    }
    seed++;
  }
  log_fatal("no game reached a wanted position");
  return 0;
}

static void generate_plays(const Game *game, move_record_t record_type,
                           MoveList *plays) {
  const MoveGenArgs args = {.game = game,
                            .move_list = plays,
                            .move_record_type = record_type,
                            .move_sort_type = MOVE_SORT_EQUITY,
                            .override_kwg = NULL,
                            .eq_margin_movegen = 0,
                            .target_equity = EQUITY_MAX_VALUE};
  generate_moves(&args);
}

static void set_wmps(const Game *game, const WMP *wmp) {
  for (int player_index = 0; player_index < 2; player_index++) {
    player_set_wmp(game_get_player(game, player_index), wmp);
  }
}

typedef struct PlayLists {
  MoveList *with_full;
  MoveList *with_view;
  MoveList *best;
} PlayLists;

static PlayLists play_lists_create(void) {
  return (PlayLists){
      .with_full = move_list_create(ROLLOUT_WMP_TEST_MAX_PLAYS),
      .with_view = move_list_create(ROLLOUT_WMP_TEST_MAX_PLAYS),
      .best = move_list_create(1),
  };
}

static void play_lists_destroy(const PlayLists *lists) {
  move_list_destroy(lists->with_full);
  move_list_destroy(lists->with_view);
  move_list_destroy(lists->best);
}

// Puts the plays of both lists best first and compares them.
static void assert_play_lists_match(const PlayLists *lists) {
  const int num_plays = move_list_get_count(lists->with_full);
  assert(num_plays < ROLLOUT_WMP_TEST_MAX_PLAYS);
  assert(move_list_get_count(lists->with_view) == num_plays);
  move_list_sort_moves(lists->with_full);
  move_list_sort_moves(lists->with_view);
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    assert_moves_are_equal(move_list_get_move(lists->with_full, play_idx),
                           move_list_get_move(lists->with_view, play_idx));
  }
}

// Every play of the player on turn is found with the view as with the full
// wordmap, and so is the best one alone, as a rollout finds it. Leaves the
// full wordmap set, and the plays in lists->with_full, best first.
static void assert_same_plays(const Game *game, const WMP *full,
                              const WMP *view, const PlayLists *lists) {
  set_wmps(game, full);
  generate_plays(game, MOVE_RECORD_ALL, lists->with_full);
  set_wmps(game, view);
  generate_plays(game, MOVE_RECORD_ALL, lists->with_view);
  generate_plays(game, MOVE_RECORD_BEST, lists->best);
  set_wmps(game, full);
  assert_play_lists_match(lists);
  assert_moves_are_equal(move_list_get_move(lists->with_full, 0),
                         move_list_get_move(lists->best, 0));
}

// Gives the player on turn random racks from all of the unseen tiles, the
// other player's among them, and checks the plays of each.
static void assert_same_plays_of_random_racks(const Game *game, const WMP *full,
                                              const WMP *view,
                                              const PlayLists *lists) {
  const int player_index = game_get_player_on_turn_index(game);
  for (int rack_idx = 0; rack_idx < ROLLOUT_WMP_TEST_RACKS; rack_idx++) {
    return_rack_to_bag(game, 1 - player_index);
    set_random_rack(game, player_index, NULL);
    set_random_rack(game, 1 - player_index, NULL);
    assert_same_plays(game, full, view, lists);
  }
}

// From game's position, whose view is given: every play of random racks, then a
// random one of them, and so on to the end of the game, several times over.
static void assert_same_plays_in_playouts(const Game *game, const WMP *full,
                                          const WMP *view,
                                          const PlayLists *lists,
                                          uint64_t seed) {
  XoshiroPRNG *prng = prng_create(seed);
  Game *playout = game_duplicate(game);
  for (int playout_idx = 0; playout_idx < ROLLOUT_WMP_TEST_PLAYOUTS;
       playout_idx++) {
    game_copy(playout, game);
    game_seed(playout, seed + (uint64_t)playout_idx);
    while (!game_over(playout)) {
      assert_same_plays_of_random_racks(playout, full, view, lists);
      const int num_plays = move_list_get_count(lists->with_full);
      const Move *play = move_list_get_move(
          lists->with_full,
          (int)prng_get_random_number(prng, (uint64_t)num_plays));
      play_move(play, playout, NULL);
    }
  }
  game_destroy(playout);
  prng_destroy(prng);
}

static BitRack create_word_key(const DictionaryWord *word, int blanked_idx) {
  BitRack key = bit_rack_create_empty();
  const int length = dictionary_word_get_length(word);
  for (int letter_idx = 0; letter_idx < length; letter_idx++) {
    bit_rack_add_letter(&key, letter_idx == blanked_idx
                                  ? BLANK_MACHINE_LETTER
                                  : dictionary_word_get_word(word)[letter_idx]);
  }
  return key;
}

// Every key of every word finds the full wordmap's entry in the view.
static void assert_view_finds_words(const WMP *full, const WMP *view,
                                    const DictionaryWordList *words) {
  const int num_words = dictionary_word_list_get_count(words);
  for (int word_idx = 0; word_idx < num_words; word_idx++) {
    const DictionaryWord *word = dictionary_word_list_get_word(words, word_idx);
    const int length = dictionary_word_get_length(word);
    // With no letter blanked, and then with each one.
    for (int blanked_idx = -1; blanked_idx < length; blanked_idx++) {
      const BitRack key = create_word_key(word, blanked_idx);
      const WMPEntry *entry = wmp_get_word_entry(full, &key, length);
      assert(entry != NULL);
      assert(wmp_get_word_entry(view, &key, length) == entry);
    }
  }
}

// The view turns away nearly every rack of the full wordmap's tables that
// makes none of the words, or it would save nothing. A rack that makes one is
// counted too, as one of num_keys.
static void assert_filter_turns_racks_away(const uint64_t *filter,
                                           uint32_t filter_shift,
                                           const WMPEntry *entries,
                                           uint32_t num_entries,
                                           uint32_t num_keys) {
  uint32_t num_passed = 0;
  for (uint32_t entry_idx = 0; entry_idx < num_entries; entry_idx++) {
    const BitRack key = wmp_entry_read_bit_rack(&entries[entry_idx]);
    num_passed +=
        wmp_filter_may_contain(filter, filter_shift, wmp_index_hash(&key));
  }
  const uint32_t max_mistakes =
      num_entries * ROLLOUT_WMP_TEST_MAX_PASS_PERCENT / 100;
  assert(num_passed <= num_keys + max_mistakes);
}

static void test_view_lookups(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp true");
  Game *game = config_game_create(config);
  MoveList *best_play = move_list_create(1);
  const RolloutWmpTestPosition position = {.bag_tiles = 10, .unseen_blanks = 1};
  play_to_position(game, best_play, &position, 1);
  const WMP *full = player_get_wmp(game_get_player(game, 0));
  DictionaryWordList *words = dictionary_word_list_create();
  generate_possible_words_with_cross_checks(game, NULL, words);
  uint32_t num_words[BOARD_DIM + 1] = {0};
  for (int word_idx = 0; word_idx < dictionary_word_list_get_count(words);
       word_idx++) {
    num_words[dictionary_word_get_length(
        dictionary_word_list_get_word(words, word_idx))]++;
  }

  WMPFilterView *view = wmp_filter_view_create(full, words, true);
  const WMP *view_wmp = wmp_filter_view_get_wmp(view);
  assert_view_finds_words(full, view_wmp, words);
  for (int length = 2; length <= BOARD_DIM; length++) {
    const WMPForLength *full_wfl = &full->wfls[length];
    const WMPForLength *view_wfl = &view_wmp->wfls[length];
    assert_filter_turns_racks_away(
        view_wfl->word_filter, view_wfl->word_filter_shift,
        full_wfl->word_map_entries, full_wfl->num_word_entries,
        num_words[length]);
    assert_filter_turns_racks_away(
        view_wfl->blank_filter, view_wfl->blank_filter_shift,
        full_wfl->blank_map_entries, full_wfl->num_blank_entries,
        num_words[length] * (uint32_t)length);
    assert(view_wfl->double_blank_filter == full_wfl->double_blank_filter);
  }

  // Without blanks to look up, racks with one find all they do in the full
  // wordmap.
  WMPFilterView *blankless_view = wmp_filter_view_create(full, words, false);
  const WMP *blankless_wmp = wmp_filter_view_get_wmp(blankless_view);
  assert_view_finds_words(full, blankless_wmp, words);
  for (int length = 2; length <= BOARD_DIM; length++) {
    assert(blankless_wmp->wfls[length].blank_filter ==
           full->wfls[length].blank_filter);
  }

  // No two of the wordmap and its views share a fingerprint, nor does one made
  // in the memory of a view that is gone.
  const uint64_t full_fingerprint = wmp_get_instance_fingerprint(full);
  const uint64_t view_fingerprint = wmp_get_instance_fingerprint(view_wmp);
  const uint64_t blankless_fingerprint =
      wmp_get_instance_fingerprint(blankless_wmp);
  assert(view_fingerprint != full_fingerprint);
  assert(blankless_fingerprint != full_fingerprint);
  assert(blankless_fingerprint != view_fingerprint);
  wmp_filter_view_destroy(view);
  view = wmp_filter_view_create(full, words, true);
  assert(wmp_get_instance_fingerprint(wmp_filter_view_get_wmp(view)) !=
         view_fingerprint);

  // The full wordmap's own tables and filters outlive its views.
  wmp_filter_view_destroy(view);
  wmp_filter_view_destroy(blankless_view);
  wmp_filter_view_destroy(NULL);
  assert(wmp_get_instance_fingerprint(full) == full_fingerprint);
  assert_view_finds_words(full, full, words);

  dictionary_word_list_destroy(words);
  move_list_destroy(best_play);
  game_destroy(game);
  config_destroy(config);
}

// What move generation remembers of the racks it looked up in one view does
// not reach the next, even one at the same address, as when the next sim's
// view is allocated where the last one's was.
static void test_views_do_not_share_cached_racks(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp true");
  Game *game = config_game_create(config);
  const PlayLists lists = play_lists_create();
  const RolloutWmpTestPosition position = {.bag_tiles = 9, .unseen_blanks = 0};
  play_to_position(game, lists.best, &position, 1);
  const WMP *full = player_get_wmp(game_get_player(game, 0));
  DictionaryWordList *words = dictionary_word_list_create();
  WMPFilterView *empty_view = wmp_filter_view_create(full, words, true);
  generate_possible_words_with_cross_checks(game, NULL, words);
  WMPFilterView *view = wmp_filter_view_create(full, words, true);

  generate_plays(game, MOVE_RECORD_ALL, lists.with_full);
  // One address for both views, with no other wordmap between them.
  WMP wmp = *wmp_filter_view_get_wmp(empty_view);
  set_wmps(game, &wmp);
  generate_plays(game, MOVE_RECORD_ALL, lists.with_view);
  assert(move_list_get_count(lists.with_view) <
         move_list_get_count(lists.with_full));
  wmp = *wmp_filter_view_get_wmp(view);
  generate_plays(game, MOVE_RECORD_ALL, lists.with_view);
  assert_play_lists_match(&lists);

  wmp_filter_view_destroy(view);
  wmp_filter_view_destroy(empty_view);
  dictionary_word_list_destroy(words);
  play_lists_destroy(&lists);
  game_destroy(game);
  config_destroy(config);
}

// The best plays of game's player on turn, as a sim's candidates.
static MoveList *create_candidates(const Game *game) {
  MoveList *candidates = move_list_create(ROLLOUT_WMP_TEST_CANDIDATES);
  generate_plays(game, MOVE_RECORD_ALL, candidates);
  move_list_sort_moves(candidates);
  return candidates;
}

// The view a long sim of game's position has. It must have one, that finds
// every word that can be played: the rarest ones too, which no random rack is
// likely to make.
static WMPFilterView *create_view(const Game *game) {
  MoveList *candidates = create_candidates(game);
  WMPFilterView *view =
      rollout_wmp_create_view(game, candidates, ROLLOUT_WMP_TEST_LONG_SIM);
  assert(view != NULL);
  move_list_destroy(candidates);
  DictionaryWordList *words = dictionary_word_list_create();
  generate_possible_words_with_cross_checks(game, NULL, words);
  assert_view_finds_words(player_get_wmp(game_get_player(game, 0)),
                          wmp_filter_view_get_wmp(view), words);
  dictionary_word_list_destroy(words);
  return view;
}

static bool makes_view(const Game *game, const MoveList *candidates,
                       uint64_t thread_generations) {
  WMPFilterView *view =
      rollout_wmp_create_view(game, candidates, thread_generations);
  wmp_filter_view_destroy(view);
  return view != NULL;
}

// Turns the first of the candidates that then makes a phony around: its tiles
// in the opposite order on the same squares.
static Move *make_phony_candidate(const Game *game,
                                  const MoveList *candidates) {
  const KWG *kwg = player_get_kwg(game_get_player(game, 0));
  for (int move_idx = 0; move_idx < move_list_get_count(candidates);
       move_idx++) {
    Move *move = move_list_get_move(candidates, move_idx);
    if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
      continue;
    }
    MachineLetter tiles[RACK_SIZE];
    int num_tiles = 0;
    for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
      if (move_get_tile(move, tile_idx) != PLAYED_THROUGH_MARKER) {
        tiles[num_tiles++] = move_get_tile(move, tile_idx);
      }
    }
    for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
      if (move_get_tile(move, tile_idx) != PLAYED_THROUGH_MARKER) {
        move_set_tile(move, tiles[--num_tiles], tile_idx);
      }
    }
    FormedWords *formed_words = formed_words_create(game_get_board(game), move);
    formed_words_populate_validities(kwg, formed_words, GAME_VARIANT_CLASSIC);
    bool is_phony = false;
    for (int word_idx = 0; word_idx < formed_words_get_num_words(formed_words);
         word_idx++) {
      is_phony =
          is_phony || !formed_words_get_word_valid(formed_words, word_idx);
    }
    formed_words_destroy(formed_words);
    if (is_phony) {
      return move;
    }
  }
  log_fatal("no candidate makes a phony turned around");
  return NULL;
}

// Every play is found with a view, from the position it was made for on.
static void test_views_find_every_play(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp true");
  Game *game = config_game_create(config);
  const PlayLists lists = play_lists_create();
  const WMP *full = player_get_wmp(game_get_player(game, 0));
  uint64_t seed = 1;
  for (size_t position_idx = 0;
       position_idx < sizeof(rollout_wmp_test_positions) /
                          sizeof(rollout_wmp_test_positions[0]);
       position_idx++) {
    const RolloutWmpTestPosition *position =
        &rollout_wmp_test_positions[position_idx];
    seed = play_to_position(game, lists.best, position, seed) + 1;
    WMPFilterView *view = create_view(game);
    assert(player_get_wmp(game_get_player(game, 0)) == full);
    assert_same_plays_in_playouts(game, full, wmp_filter_view_get_wmp(view),
                                  &lists, seed);
    wmp_filter_view_destroy(view);

    // The same with a phony on the board, and three tiles of the other
    // player's rack known and the rest in the bag.
    MoveList *candidates = create_candidates(game);
    play_move(make_phony_candidate(game, candidates), game, NULL);
    move_list_destroy(candidates);
    if (game_over(game)) {
      continue;
    }
    const int other_index = 1 - game_get_player_on_turn_index(game);
    Rack known_tiles;
    rack_copy(&known_tiles,
              player_get_rack(game_get_player(game, other_index)));
    for (int ml = 0; ml < rack_get_dist_size(&known_tiles); ml++) {
      while (rack_get_letter(&known_tiles, ml) > 0 &&
             rack_get_total_letters(&known_tiles) > 3) {
        rack_take_letter(&known_tiles, (MachineLetter)ml);
      }
    }
    return_rack_to_bag(game, other_index);
    const bool drew_known_tiles =
        draw_rack_from_bag(game, other_index, &known_tiles);
    assert(drew_known_tiles);
    view = create_view(game);
    assert_same_plays_in_playouts(game, full, wmp_filter_view_get_wmp(view),
                                  &lists, seed);
    wmp_filter_view_destroy(view);
  }
  play_lists_destroy(&lists);
  game_destroy(game);
  config_destroy(config);
}

// A view is made only when the words that can be played are known for certain,
// and only when it pays.
static void test_when_views_are_made(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp true");
  Game *game = config_game_create(config);
  MoveList *best_play = move_list_create(1);
  const RolloutWmpTestPosition late = {.bag_tiles = 5, .unseen_blanks = 0};
  play_to_position(game, best_play, &late, 1);
  char *late_cgp = game_get_cgp(game, true);
  MoveList *no_candidates = move_list_create(1);
  MoveList *candidates = create_candidates(game);
  assert(makes_view(game, candidates, ROLLOUT_WMP_TEST_LONG_SIM));
  assert(makes_view(game, no_candidates, ROLLOUT_WMP_TEST_LONG_SIM));
  assert(!makes_view(game, candidates, 0));
  assert(!makes_view(game, candidates, 1000));

  // Players with different wordmaps, or without one.
  const WMP *full = player_get_wmp(game_get_player(game, 0));
  const WMP other = *full;
  player_set_wmp(game_get_player(game, 1), &other);
  assert(!makes_view(game, candidates, ROLLOUT_WMP_TEST_LONG_SIM));
  player_set_wmp(game_get_player(game, 1), NULL);
  assert(!makes_view(game, candidates, ROLLOUT_WMP_TEST_LONG_SIM));
  set_wmps(game, NULL);
  assert(!makes_view(game, candidates, ROLLOUT_WMP_TEST_LONG_SIM));
  set_wmps(game, full);

  // One phony among the candidates, whatever its place.
  assert(makes_view(game, candidates, ROLLOUT_WMP_TEST_LONG_SIM));
  make_phony_candidate(game, candidates);
  assert(!makes_view(game, candidates, ROLLOUT_WMP_TEST_LONG_SIM));
  move_list_destroy(candidates);

  // Too many tiles in the bag, and two blanks to come.
  const RolloutWmpTestPosition early = {.bag_tiles = 40, .unseen_blanks = 0};
  play_to_position(game, best_play, &early, 1);
  candidates = create_candidates(game);
  assert(!makes_view(game, candidates, ROLLOUT_WMP_TEST_LONG_SIM));
  move_list_destroy(candidates);
  const RolloutWmpTestPosition blanks = {.bag_tiles = 7, .unseen_blanks = 2};
  play_to_position(game, best_play, &blanks, 1);
  candidates = create_candidates(game);
  assert(!makes_view(game, candidates, ROLLOUT_WMP_TEST_LONG_SIM));
  move_list_destroy(candidates);
  game_destroy(game);
  config_destroy(config);

  // Other variants, whose words are not found by their letters in a row, and
  // players of two lexica, whose cross words can be of the other's. Without
  // candidates, as theirs can be phonies in the first lexicon's classic play.
  const char *const settings[] = {
      "set -lex CSW21 -wmp true -var wordsmog",
      "set -lex CSW21 -wmp true -var woadwage",
      "set -l1 CSW21 -l2 NWL20 -w1 true -w2 false",
  };
  for (size_t settings_idx = 0;
       settings_idx < sizeof(settings) / sizeof(settings[0]); settings_idx++) {
    config = config_create_or_die(settings[settings_idx]);
    game = config_game_create(config);
    load_cgp_or_die(game, late_cgp);
    // One wordmap for both, so that only the words rule the view out.
    set_wmps(game, player_get_wmp(game_get_player(game, 0)));
    assert(!makes_view(game, no_candidates, ROLLOUT_WMP_TEST_LONG_SIM));
    game_destroy(game);
    config_destroy(config);
  }
  move_list_destroy(no_candidates);
  free(late_cgp);
  move_list_destroy(best_play);
}

// A sim of the config's position whose rollouts look words up in a view of the
// wordmap, or with uses_view false in the wordmap itself: the second player
// then has another copy of it, which no view is made of.
static void sim_position(Config *config, SimCtx **sim_ctx, bool uses_view,
                         bool expects_view, SimResults *sim_results) {
  // Each sim moves the seed on.
  load_and_exec_config_or_die(config, "set -seed 7");
  load_and_exec_config_or_die(config, "gen");
  Player *second_player = game_get_player(config_get_game(config), 1);
  const WMP *full = player_get_wmp(second_player);
  const WMP copy = *full;
  if (!uses_view) {
    player_set_wmp(second_player, &copy);
  }
  assert(config_simulate_and_return_status(
             config, sim_ctx, NULL, sim_results) == ERROR_STATUS_SUCCESS);
  assert(sim_ctx_has_rollout_wmp_view(*sim_ctx) == (uses_view && expects_view));
  // The sim leaves the caller's game as it was.
  assert(player_get_wmp(game_get_player(config_get_game(config), 0)) == full);
  player_set_wmp(second_player, full);
}

typedef struct RolloutWmpTestSimPosition {
  RolloutWmpTestPosition position;
  bool expects_view;
} RolloutWmpTestSimPosition;

// Sims of several positions on one context give the results they give without
// views: each has a view of its own position or, from a bag too full for one or
// for so few rollouts as an endgame gets, none. The positions are of different
// games, so that no view has the words of the next.
static void assert_sims_match(const char *options) {
  static const RolloutWmpTestSimPosition positions[] = {
      {{3, 0}, true},
      {{1, 0}, true},
      {{25, 0}, false},
      {{0, 0}, false},
  };
  char *settings = get_formatted_string(
      "set -lex CSW21 -wmp true -numplays 5 -scond none -sinfer false "
      "-tlim 0 %s",
      options);
  Config *config = config_create_or_die(settings);
  free(settings);
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  MoveList *best_play = move_list_create(1);
  SimCtx *view_ctx = NULL;
  SimCtx *plain_ctx = NULL;
  SimResults *view_results = sim_results_create(0);
  SimResults *plain_results = sim_results_create(0);
  uint64_t seed = 1;
  for (size_t position_idx = 0;
       position_idx < sizeof(positions) / sizeof(positions[0]);
       position_idx++) {
    const RolloutWmpTestSimPosition *position = &positions[position_idx];
    seed = play_to_position(config_get_game(config), best_play,
                            &position->position, seed) +
           1;
    sim_position(config, &view_ctx, true, position->expects_view, view_results);
    sim_position(config, &plain_ctx, false, position->expects_view,
                 plain_results);
    assert_sim_results_equal(view_results, plain_results);
  }
  sim_results_destroy(plain_results);
  sim_results_destroy(view_results);
  sim_ctx_destroy(plain_ctx);
  sim_ctx_destroy(view_ctx);
  move_list_destroy(best_play);
  config_destroy(config);
}

// Whether a sim of the config's position under options, which stay set, has a
// view.
static bool sim_has_view(Config *config, const char *options) {
  load_and_exec_config_or_die(config, options);
  SimCtx *sim_ctx = NULL;
  SimResults *sim_results = sim_results_create(0);
  assert(config_simulate_and_return_status(
             config, &sim_ctx, NULL, sim_results) == ERROR_STATUS_SUCCESS);
  const bool has_view = sim_ctx_has_rollout_wmp_view(sim_ctx);
  sim_results_destroy(sim_results);
  sim_ctx_destroy(sim_ctx);
  return has_view;
}

// A sim has a view when the rollouts it is likely to play are enough, however
// it is limited.
static void test_short_sims_have_no_view(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -threads 1 -plies 2 -numplays 5 -sinfer false "
      "-scond none -tlim 0");
  load_and_exec_config_or_die(config, "cgp " EMPTY_CGP);
  MoveList *best_play = move_list_create(1);
  const RolloutWmpTestPosition late = {.bag_tiles = 3, .unseen_blanks = 0};
  play_to_position(config_get_game(config), best_play, &late, 1);
  load_and_exec_config_or_die(config, "gen");
  assert(sim_has_view(config, "set -it 5500"));
  assert(!sim_has_view(config, "set -it 1000"));
  assert(!sim_has_view(config, "set -it 5500 -tlim 0.01"));
  // Two threads play half of the rollouts each.
  assert(!sim_has_view(config, "set -it 5500 -tlim 0 -threads 2"));
  // One that stops once it is sure plays many more rollouts than each play's
  // fewest, but no more than its limit.
  assert(sim_has_view(config, "set -threads 1 -scond 95 -minp 1"));
  assert(!sim_has_view(config, "set -it 1000"));
  assert(sim_has_view(config, "set -it 5500 -minp 1100"));
  MovegenBudget budget;
  movegen_budget_init(&budget, 1000);
  MovegenBudget *previous = gen_set_movegen_budget(&budget);
  assert(!sim_has_view(config, "set -scond none"));
  (void)gen_set_movegen_budget(previous);
  move_list_destroy(best_play);
  config_destroy(config);
}

static void test_sims_match(void) {
  assert_sims_match("-threads 1 -plies 2 -it 5500 -scensus true");
  // Round robin, because the other sampling rule picks the next play by the
  // results so far, which two threads finish in no fixed order.
  assert_sims_match(
      "-threads 2 -sr rr -plies 5 -it 11000 -scensus false -pat CSW21");
}

void test_rollout_wmp(void) {
  // The other board size has no wordmap in the test data.
  if (BOARD_DIM != 15) {
    return;
  }
  test_view_lookups();
  test_views_do_not_share_cached_racks();
  test_views_find_every_play();
  test_when_views_are_made();
  test_short_sims_have_no_view();
  test_sims_match();
}

#endif // MAGPIE_BIG
