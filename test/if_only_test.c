#include "if_only_test.h"

#include "../src/def/autoplay_defs.h"
#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/def/wordsmog_defs.h"
#include "../src/ent/autoplay_results.h"
#include "../src/ent/bag.h"
#include "../src/ent/best_move_carry.h"
#include "../src/ent/board.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/if_only_board.h"
#include "../src/ent/if_only_move.h"
#include "../src/ent/if_only_play.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/opening_move.h"
#include "../src/ent/pat_board_cache.h"
#include "../src/ent/pat_features.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/words.h"
#include "../src/ent/xoshiro.h"
#include "../src/impl/analyze.h"
#include "../src/impl/autoplay.h"
#include "../src/impl/census_play_scores.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/gcg.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/play_chooser.h"
#include "../src/impl/play_dominance.h"
#include "../src/impl/wordsmog_arrangement.h"
#include "../src/str/move_string.h"
#include "../src/str/validated_moves_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
#include "test_platform.h"
#include "test_util.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef MAGPIE_BIG

// The tests of If Only and Lonify, which only a big build has. The words and
// squares in them fit both board sizes, so positions start from tiles on the
// board and not from an opening play.

enum {
  IF_ONLY_TEST_CGP_SIZE = 4096,
  IF_ONLY_TEST_PLAYS = 300,
  // More than any of the tests' positions have.
  IF_ONLY_MOST_PLAYS = 200000,
  IF_ONLY_TEST_ARRANGEMENTS = 5000,
  IF_ONLY_IDENTITY_MOVES = 12,
  IF_ONLY_SAME_TILES_MOVES = 4,
  // The iterations of each of autoplay's sims, and how many of a play there are
  // between the times that the sim prints.
  IF_ONLY_AUTOPLAY_ITERATIONS = 20,
  IF_ONLY_AUTOPLAY_PRINT_INTERVAL = 1,
  // A game takes much longer on the larger board.
  // NOLINTNEXTLINE(misc-redundant-expression)
  IF_ONLY_TEST_GAMES = BOARD_DIM == DEFAULT_BOARD_DIM ? 3 : 1,
  // With more on the rack, and one for a flip, there are too many plays to
  // check them all.
  // NOLINTNEXTLINE(misc-redundant-expression)
  IF_ONLY_MOST_BLANKS_CHECKED = BOARD_DIM == DEFAULT_BOARD_DIM ? 1 : 0,
};

// Lonify's words come from a wordmap, or from a lexicon of alphagrams.
#define LONIFY_WMP_SETTINGS                                                    \
  "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "            \
  "-numplays 1 -threads 1 -var lonify"
#define LONIFY_ALPHA_SETTINGS                                                  \
  "set -lex CSW21_alpha -wmp false -s1 equity -s2 equity -r1 all -r2 all "     \
  "-numplays 1 -threads 1 -var lonify"
#define WORDSMOG_ALPHA_SETTINGS                                                \
  "set -lex CSW21_alpha -wmp false -s1 equity -s2 equity -r1 all -r2 all "     \
  "-numplays 1 -threads 1 -var wordsmog"
#define IF_ONLY_SETTINGS                                                       \
  "set -lex CSW21 -wmp false -s1 equity -s2 equity -r1 all -r2 all "           \
  "-numplays 1 -threads 1 "

#define IF_ONLY_WMP_SETTINGS                                                   \
  "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "            \
  "-numplays 1 -threads 1 "

// Letters on the board, across from (row, col).
typedef struct BoardWord {
  int row;
  int col;
  const char *letters;
} BoardWord;

// The CGP of a board with the words, blanks (what follows the last row's slash,
// or NULL for no slash) and rest (the racks, scores and scoreless turns). The
// caller frees it.
static char *make_cgp(const BoardWord *words, int num_words, const char *blanks,
                      const char *rest) {
  StringBuilder *sb = string_builder_create();
  for (int row = 0; row < BOARD_DIM; row++) {
    int col = 0;
    for (int word_idx = 0; word_idx < num_words; word_idx++) {
      const BoardWord *word = &words[word_idx];
      if (word->row != row) {
        continue;
      }
      if (word->col > col) {
        string_builder_add_int(sb, word->col - col);
      }
      string_builder_add_string(sb, word->letters);
      col = word->col + (int)string_length(word->letters);
    }
    if (col < BOARD_DIM) {
      string_builder_add_int(sb, BOARD_DIM - col);
    }
    if (row < BOARD_DIM - 1 || blanks != NULL) {
      string_builder_add_char(sb, '/');
    }
  }
  if (blanks != NULL) {
    string_builder_add_string(sb, blanks);
  }
  string_builder_add_formatted_string(sb, " %s", rest);
  return string_builder_dump_and_destroy(sb, NULL);
}

// RETAINS from 8D, its S at J8, or its I at H8 and its S, blanks.
static const BoardWord retains_with_blank_s[] = {{7, 3, "RETAINs"}};
static const BoardWord retains_with_two_blanks[] = {{7, 3, "RETAiNs"}};

static void load_words(Game *game, const BoardWord *words, int num_words,
                       const char *blanks, const char *rest) {
  char *cgp = make_cgp(words, num_words, blanks, rest);
  load_cgp_or_die(game, cgp);
  free(cgp);
}

static void assert_cgp_error(const Game *game, const BoardWord *words,
                             int num_words, const char *blanks,
                             const char *rest, error_code_t expected) {
  char *cgp = make_cgp(words, num_words, blanks, rest);
  Game *loaded = game_duplicate(game);
  ErrorStack *error_stack = error_stack_create();
  game_load_cgp(loaded, cgp, error_stack);
  assert(error_stack_top(error_stack) == expected);
  error_stack_destroy(error_stack);
  game_destroy(loaded);
  free(cgp);
}

static MachineLetter get_tile(const Game *game, const char *letter) {
  return ld_hl_to_ml(game_get_ld(game), letter);
}

static void assert_on_board(const Game *game, int row, int col,
                            const char *letter, const char *tile_under) {
  const Board *board = game_get_board(game);
  assert(board_get_letter(board, row, col) == get_tile(game, letter));
  assert(board_get_tile_under_fake_blank(board, row, col) ==
         (tile_under == NULL ? 0 : get_tile(game, tile_under)));
}

static void assert_player(const Game *game, int player_index, const char *rack,
                          int score) {
  const Player *player = game_get_player(game, player_index);
  assert_rack_equals_string(game_get_ld(game), player_get_rack(player), rack);
  assert(player_get_score(player) == int_to_equity(score));
}

// The game must be the one that loads from the CGP it writes: the same tiles,
// scores, anchors and cross sets. Both of the CGP's writers must write it.
static void assert_same_as_reloaded(const Game *game) {
  char *cgp = game_get_cgp(game, true);
  char short_cgp[IF_ONLY_TEST_CGP_SIZE];
  game_get_cgp_string(game, true, short_cgp, sizeof(short_cgp));
  assert_strings_equal(cgp, short_cgp);
  Game *loaded = game_duplicate(game);
  load_cgp_or_die(loaded, cgp);
  assert_boards_are_equal(game_get_board(game), game_get_board(loaded));
  assert_bags_are_equal(game_get_bag(game), game_get_bag(loaded));
  const int on_turn = game_get_player_on_turn_index(game);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    const Player *player =
        game_get_player(game, player_idx == 0 ? on_turn : 1 - on_turn);
    const Player *loaded_player = game_get_player(loaded, player_idx);
    assert(racks_are_equal(player_get_rack(player),
                           player_get_rack(loaded_player)));
    assert(player_get_score(player) == player_get_score(loaded_player));
  }
  game_destroy(loaded);
  free(cgp);
}

// Every tile must be somewhere once.
static void assert_all_tiles_accounted_for(const Game *game) {
  const LetterDistribution *ld = game_get_ld(game);
  int counts[MAX_ALPHABET_SIZE] = {0};
  bag_increment_unseen_count(game_get_bag(game), counts);
  const Board *board = game_get_board(game);
  for (int row = 0; row < BOARD_DIM; row++) {
    for (int col = 0; col < BOARD_DIM; col++) {
      if (!board_is_empty(board, row, col)) {
        const MachineLetter tile = board_get_tile_letter(board, row, col);
        counts[get_is_blanked(tile) ? BLANK_MACHINE_LETTER : tile]++;
      }
    }
  }
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      counts[ml] += rack_get_letter(
          player_get_rack(game_get_player(game, player_idx)), ml);
    }
    assert(counts[ml] == ld_get_dist(ld, ml));
  }
}

static ValidatedMoves *load_move(const Game *game, const char *move_string,
                                 bool allow_phonies) {
  return validated_moves_create_and_assert_status(
      game, game_get_player_on_turn_index(game), move_string, allow_phonies,
      true, ERROR_STATUS_SUCCESS);
}

static void assert_move_error(const Game *game, const char *move_string,
                              bool allow_phonies, error_code_t expected) {
  validated_moves_destroy(validated_moves_create_and_assert_status(
      game, game_get_player_on_turn_index(game), move_string, allow_phonies,
      true, expected));
}

// The score of a move that is valid, and written as expected (NULL for as it
// was given).
static int get_score(const Game *game, const char *move_string,
                     const char *expected) {
  ValidatedMoves *vms = load_move(game, move_string, false);
  assert(!validated_moves_is_phony(vms, 0));
  const Move *move = validated_moves_get_move(vms, 0);
  StringBuilder *sb = string_builder_create();
  string_builder_add_move(sb, game_get_board(game), move, game_get_ld(game),
                          false);
  assert_strings_equal(string_builder_peek(sb),
                       expected == NULL ? move_string : expected);
  char short_string[IF_ONLY_TEST_CGP_SIZE];
  move_get_string(move, game_get_board(game), game_get_ld(game), false,
                  short_string, sizeof(short_string));
  assert_strings_equal(string_builder_peek(sb), short_string);

  // As a UCGI move, it must be read as the same move.
  string_builder_clear(sb);
  string_builder_add_ucgi_move(sb, move, game_get_board(game),
                               game_get_ld(game));
  ValidatedMoves *read_vms = load_move(game, string_builder_peek(sb), false);
  assert(compare_moves(move, validated_moves_get_move(read_vms, 0), true) ==
         -1);
  validated_moves_destroy(read_vms);
  string_builder_destroy(sb);
  const int score = equity_to_int(move_get_score(move));
  validated_moves_destroy(vms);
  return score;
}

static void play(Game *game, const char *move_string, bool is_phony) {
  ValidatedMoves *vms = load_move(game, move_string, true);
  assert(validated_moves_is_phony(vms, 0) == is_phony);
  play_move_without_drawing_tiles(validated_moves_get_move(vms, 0), game);
  validated_moves_destroy(vms);
  assert_all_tiles_accounted_for(game);
  assert_same_as_reloaded(game);
}

static void test_variants(void) {
  assert(get_game_variant_type_from_name("ifonly") == GAME_VARIANT_IF_ONLY);
  assert(get_game_variant_type_from_name("Lonify") == GAME_VARIANT_LONIFY);
  assert(get_game_variant_type_from_name("if only") == GAME_VARIANT_UNKNOWN);
  const struct {
    game_variant_t variant;
    game_variant_t word_rules;
    bool is_wordsmog;
    bool is_if_only;
  } variants[] = {
      {GAME_VARIANT_CLASSIC, GAME_VARIANT_CLASSIC, false, false},
      {GAME_VARIANT_WORDSMOG, GAME_VARIANT_WORDSMOG, true, false},
      {GAME_VARIANT_WOADWAGE, GAME_VARIANT_WOADWAGE, false, false},
      {GAME_VARIANT_IF_ONLY, GAME_VARIANT_CLASSIC, false, true},
      {GAME_VARIANT_LONIFY, GAME_VARIANT_WORDSMOG, true, true},
  };
  for (size_t idx = 0; idx < sizeof(variants) / sizeof(variants[0]); idx++) {
    const game_variant_t variant = variants[idx].variant;
    assert(game_variant_word_rules(variant) == variants[idx].word_rules);
    assert(game_variant_is_wordsmog(variant) == variants[idx].is_wordsmog);
    assert(game_variant_is_if_only(variant) == variants[idx].is_if_only);
  }
}

static void test_flip_notation(Game *game) {
  // On the empty board, over the centre with six letters or more.
  const int middle = (BOARD_DIM / 2) + 1;
  const char column = (char)('A' + (BOARD_DIM / 2) - 5);
  char *position = get_formatted_string("%d%c", middle, column);
  load_words(game, NULL, 0, NULL, "AEINQRT/ 0/0 0");
  char *flip = get_formatted_string("%s RETAINs/Q", position);
  const int score = get_score(game, flip, NULL);
  ValidatedMoves *vms = load_move(game, flip, false);
  const Move *move = validated_moves_get_move(vms, 0);
  const IfOnlyMove if_only = move_get_if_only(move);
  assert(if_only.flipped_index == 6);
  assert(if_only.flipped_tile == get_tile(game, "Q"));
  assert(!if_only_move_has_swap(if_only));
  assert(move_get_rack_tile(move, 6) == get_tile(game, "Q"));
  assert(move_get_rack_tile(move, 0) == get_tile(game, "R"));
  Rack leave;
  get_leave_for_move(move, game, &leave);
  assert(rack_is_empty(&leave));
  // The opening book has no room for the Q, so it must not take the move.
  OpeningMove opening_move;
  assert(!opening_move_encode(move, &opening_move));
  validated_moves_destroy(vms);
  free(flip);

  // A real blank there scores the same.
  load_words(game, NULL, 0, NULL, "AEINRT?/ 0/0 0");
  char *text = get_formatted_string("%s RETAINs/?", position);
  assert(get_score(game, text, NULL) == score);
  free(text);
  const struct {
    const char *rack;
    const char *tiles;
    bool allow_phonies;
    error_code_t expected;
  } errors[] = {
      // An entry for each blank, and only for blanks.
      {"AEINRT?", "RETAINs", false,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      {"AEINRT?", "RETAINs/", true,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      {"AEINRT?", "RETAINs/??", false,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      {"AEINQRT", "RETAINs/QA", false,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      {"AEINRST", "RETAINS/", false,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      {"AEINRST", "RETAINS/S", false,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      // An uppercase one, and nothing else.
      {"AEINQRT", "RETAINs/q", false,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      {"AEINQRT", "RETAINs/!", false,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      {"AEINQRT", "RETAINs/Q/", false,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      // At most one flip, whatever is allowed.
      {"AENQRTV", "RETAiNs/VQ", false,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      {"AENQRTV", "RETAiNs/VQ", true,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS},
      // The tiles have to be on the rack.
      {"AEINQRT", "RETAINs/Z", true,
       ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK},
      {"AEINQRT", "RETAINs/?", true,
       ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK},
      {"AEINRT?", "RETAINs/Q", true,
       ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK},
      // A flip needs 50 points, unless phonies are allowed.
      {"AEINQRT", "RETAIN", false, ERROR_STATUS_SUCCESS},
      {"AEINQRT", "sTRAIN/Q", false,
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_SCORE_TOO_LOW},
      {"AEINQRT", "sTRAIN/Q", true, ERROR_STATUS_SUCCESS},
  };
  for (size_t idx = 0; idx < sizeof(errors) / sizeof(errors[0]); idx++) {
    char *rest = get_formatted_string("%s/ 0/0 0", errors[idx].rack);
    load_words(game, NULL, 0, NULL, rest);
    free(rest);
    text = get_formatted_string("%s %s", position, errors[idx].tiles);
    assert_move_error(game, text, errors[idx].allow_phonies,
                      errors[idx].expected);
    free(text);
  }

  // The blanks a play goes through have no entry.
  load_words(game, retains_with_two_blanks, 1, "V?", "CEIINQT/ 0/0 0");
  assert(get_score(game, "H7 T.C", "H7 T(i)C") > 0);
  assert_move_error(game, "H7 T.C/V", true,
                    ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_BLANKS);
  free(position);
}

static void test_flip_makes_phony(Game *game) {
  load_words(game, retains_with_blank_s, 1, "Q", "AAEHOTX/ 0/64 0");
  // 49 points or fewer with a valid word is a phony, and only for the flip.
  ValidatedMoves *vms = load_move(game, "9G HOe/X", true);
  assert(validated_moves_is_phony(vms, 0));
  char *phonies = validated_move_get_phonies_formed(game_get_ld(game), vms, 0);
  assert(phonies != NULL);
  free(phonies);
  validated_moves_destroy(vms);
  vms = load_move(game, "9G HOE", true);
  const bool is_phony = validated_moves_is_phony(vms, 0);
  validated_moves_destroy(vms);
  vms = load_move(game, "9G HOe/X", true);
  const FormedWords *words = validated_moves_get_formed_words(vms, 0);
  bool forms_phony = false;
  for (int idx = 0; idx < formed_words_get_num_words(words); idx++) {
    forms_phony = forms_phony || !formed_words_get_word_valid(words, idx);
  }
  assert(forms_phony == is_phony);
  validated_moves_destroy(vms);
}

static void test_exactly_enough_for_flip(Config *config) {
  // The same play with bonuses that make it 49 and 50 points: it needs the
  // bonus to be counted, and 50 to be enough.
  char *move_string = get_formatted_string(
      "%d%c RETAINs/E", (BOARD_DIM / 2) + 1, (char)('A' + (BOARD_DIM / 2)));
  int num_scores_of_49_or_50 = 0;
  for (int bonus = 0; bonus <= 60; bonus++) {
    char *command = get_formatted_string("set -bb %d", bonus);
    load_and_exec_config_or_die(config, command);
    free(command);
    Game *game = config_game_create(config);
    load_words(game, NULL, 0, NULL, "AEEINRT/ 0/0 0");
    ValidatedMoves *vms = load_move(game, move_string, true);
    const int score =
        equity_to_int(move_get_score(validated_moves_get_move(vms, 0)));
    num_scores_of_49_or_50 += score == 49 || score == 50 ? 1 : 0;
    assert(validated_moves_is_phony(vms, 0) == (score < 50));
    validated_moves_destroy(vms);
    assert_move_error(game, move_string, false,
                      score < 50
                          ? ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_SCORE_TOO_LOW
                          : ERROR_STATUS_SUCCESS);
    game_destroy(game);
  }
  assert(num_scores_of_49_or_50 == 2);
  free(move_string);
  load_and_exec_config_or_die(config, "set -bb 50");
}

static void test_cgp(Game *game) {
  // A game without a fake blank writes the CGP it did.
  char *cgp = make_cgp(retains_with_two_blanks, 1, NULL, "ABCDEFS/ 64/0 0");
  load_cgp_or_die(game, cgp);
  assert_on_board(game, 7, 7, "i", NULL);
  const Bag *bag = game_get_bag(game);
  const int num_blanks = ld_get_dist(game_get_ld(game), BLANK_MACHINE_LETTER);
  const int num_qs = ld_get_dist(game_get_ld(game), get_tile(game, "Q"));
  assert(bag_get_letter(bag, BLANK_MACHINE_LETTER) == num_blanks - 2);
  assert(bag_get_letter(bag, get_tile(game, "Q")) == num_qs);
  assert_game_matches_cgp(game, cgp, false);
  free(cgp);

  // One with some gives each blank its entry.
  cgp = make_cgp(retains_with_two_blanks, 1, "?Q", "ABCDEFS/ 64/0 0");
  load_cgp_or_die(game, cgp);
  assert_on_board(game, 7, 7, "i", NULL);
  assert_on_board(game, 7, 9, "s", "Q");
  assert(bag_get_letter(bag, BLANK_MACHINE_LETTER) == num_blanks - 1);
  assert(bag_get_letter(bag, get_tile(game, "Q")) == num_qs - 1);
  assert_game_matches_cgp(game, cgp, false);
  assert_all_tiles_accounted_for(game);
  assert_same_as_reloaded(game);

  // The next position has none of them.
  load_words(game, retains_with_two_blanks, 1, NULL, "ABCDEFS/ 64/0 0");
  assert_on_board(game, 7, 9, "s", NULL);
  free(cgp);

  // A board can have more blanks than there are real ones, down its rows.
  const BoardWord words[] = {
      {6, 8, "zo"}, {7, 3, "RETaiNs"}, {8, 9, "h"}, {8, 11, "x"}};
  cgp = make_cgp(words, 4, "AO??IVE", "AEE/IIO 10/20 1");
  load_cgp_or_die(game, cgp);
  assert_on_board(game, 6, 8, "z", "A");
  assert_on_board(game, 6, 9, "o", "O");
  assert_on_board(game, 7, 6, "a", NULL);
  assert_on_board(game, 7, 7, "i", NULL);
  assert_on_board(game, 7, 9, "s", "I");
  assert_on_board(game, 8, 9, "h", "V");
  assert_on_board(game, 8, 11, "x", "E");
  assert_game_matches_cgp(game, cgp, false);
  assert_all_tiles_accounted_for(game);
  assert_same_as_reloaded(game);
  // What reads the unseen tiles from the board must see the tiles under them.
  uint8_t unseen[MAX_ALPHABET_SIZE];
  uint8_t tally[MAX_ALPHABET_SIZE];
  const Rack *rack = player_get_rack(game_get_player(game, 0));
  pat_compute_unseen_counts(board_get_readonly_lanes(game_get_board(game), 0),
                            game_get_ld(game), rack, unseen);
  census_get_unseen_tally(game, tally);
  int bag_counts[MAX_ALPHABET_SIZE] = {0};
  bag_increment_unseen_count(game_get_bag(game), bag_counts);
  for (int ml = 0; ml < ld_get_size(game_get_ld(game)); ml++) {
    const int other_rack = rack_get_letter(
        player_get_rack(game_get_player(game, 1)), (MachineLetter)ml);
    assert(unseen[ml] == bag_counts[ml] + other_rack);
    assert(tally[ml] ==
           bag_counts[ml] + other_rack + rack_get_letter(rack, ml));
  }
  free(cgp);

  assert_cgp_error(game, retains_with_two_blanks, 1, "Q", "/ 0/0 0",
                   ERROR_STATUS_CGP_PARSE_IF_ONLY_BLANKS);
  assert_cgp_error(game, retains_with_two_blanks, 1, "?QA", "/ 0/0 0",
                   ERROR_STATUS_CGP_PARSE_IF_ONLY_BLANKS);
  assert_cgp_error(game, retains_with_two_blanks, 1, "?q", "/ 0/0 0",
                   ERROR_STATUS_CGP_PARSE_IF_ONLY_BLANKS);
  assert_cgp_error(game, retains_with_two_blanks, 1, "?!", "/ 0/0 0",
                   ERROR_STATUS_CGP_PARSE_IF_ONLY_BLANKS);
  // The tiles under fake blanks are used, and the blanks not.
  assert_cgp_error(game, retains_with_two_blanks, 1, "JQ", "JJQQ/ 0/0 0",
                   ERROR_STATUS_CGP_PARSE_RACK_LETTERS_NOT_IN_BAG);
  assert_cgp_error(game, retains_with_two_blanks, 1, "?Q", "?????/ 0/0 0",
                   ERROR_STATUS_CGP_PARSE_RACK_LETTERS_NOT_IN_BAG);
  assert_cgp_error(game, words, 4, "QQQQQQQ", "/ 0/0 0",
                   ERROR_STATUS_CGP_PARSE_BOARD_LETTERS_NOT_IN_BAG);
  assert_cgp_error(game, retains_with_two_blanks, 1, "?Q/?Q", "/ 0/0 0",
                   ERROR_STATUS_CGP_PARSE_INVALID_NUMBER_OF_BOARD_ROWS);
}

static void test_swap(Game *game) {
  load_words(game, retains_with_blank_s, 1, "Q", "AEKNOST/ 0/64 0");
  // The S on the board scores 1 once it is a real one.
  const int score_before = get_score(game, "J8 .OAK", "J8 (s)OAK");
  const char *swap_move = "@J8 J8 .OAK";
  assert(get_score(game, swap_move, "@J8 J8 (S)OAK") == score_before + 1);
  ValidatedMoves *vms = load_move(game, swap_move, false);
  const Move *move = validated_moves_get_move(vms, 0);
  Rack leave;
  get_leave_for_move(move, game, &leave);
  assert_rack_equals_string(game_get_ld(game), &leave, "ENQT");
  StringBuilder *sb = string_builder_create();
  string_builder_add_move_leave(sb, player_get_rack(game_get_player(game, 0)),
                                move, game_get_ld(game));
  assert_strings_equal(string_builder_peek(sb), "ENQT");
  string_builder_destroy(sb);
  validated_moves_destroy(vms);

  play(game, swap_move, false);
  assert_on_board(game, 7, 9, "S", NULL);
  assert_player(game, 0, "ENQT", score_before + 1);
  assert(game_get_consecutive_scoreless_turns(game) == 0);

  // The square and the rest, each in either case and order.
  load_words(game, retains_with_blank_s, 1, "Q", "AEKNOST/ 0/64 0");
  assert(get_score(game, "@8j j8 .OAK", "@J8 J8 (S)OAK") == score_before + 1);
  assert(get_score(game, "  @J8   pass ", "@J8 pass") == 0);
  assert(get_score(game, "@J8 ex AQ", "@J8 (exch AQ)") == 0);
  const struct {
    const char *move_string;
    error_code_t expected;
  } errors[] = {
      // No fake blank there, or no square at all.
      {"@I8 pass", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"@A1 pass", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"@ pass", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"@J pass", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"@88 pass", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"@J0 pass", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"@J8J pass", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"@J999999999999 pass",
       ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"@Z8 pass", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      // A turn is one swap and a move.
      {"@J8", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"@J8 @J8 pass", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"@J8 J8 .OAK QE", ERROR_STATUS_MOVE_VALIDATION_EXCESS_FIELDS},
      // The S is given, and the Q taken.
      {"@J8 ex S", ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK},
      {"ex Q", ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK},
      // The square has a real S after it, and a blank before.
      {"@J8 J8 SOAK", ERROR_STATUS_SUCCESS},
      {"@J8 J8 sOAK", ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_BOARD_MISMATCH},
      {"J8 SOAK", ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_BOARD_MISMATCH},
      {"J8 sOAK", ERROR_STATUS_SUCCESS},
  };
  for (size_t idx = 0; idx < sizeof(errors) / sizeof(errors[0]); idx++) {
    assert_move_error(game, errors[idx].move_string, true,
                      errors[idx].expected);
  }
  // A blank can't be swapped for the S, and a real one can't be swapped.
  load_words(game, retains_with_blank_s, 1, "Q", "AEKNOT?/ 0/64 0");
  assert_move_error(game, "@J8 pass", true,
                    ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP);
  load_words(game, retains_with_blank_s, 1, "?", "AEKNOST/ 0/64 0");
  assert_move_error(game, "@J8 pass", true,
                    ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP);

  // The tile taken can be used at once: flipped, or thrown in.
  load_words(game, retains_with_blank_s, 1, "Q", "ABCDEFS/ 0/64 0");
  assert(get_score(game, "@J8 E6 FE.DBACk/Q", "@J8 E6 FE(E)DBACk/Q") >= 50);
  play(game, "@J8 E6 FE.DBACk/Q", false);
  assert_on_board(game, 7, 9, "S", NULL);
  assert_on_board(game, 12, 4, "k", "Q");
  assert_player(game, 0, "",
                player_get_score(game_get_player(game, 0)) / int_to_equity(1));
}

static void test_scoreless_swaps(Game *game) {
  load_words(game, retains_with_blank_s, 1, "Q", "AEKNOST/BDFGHIL 5/64 2");
  play(game, "@J8 pass", false);
  assert_on_board(game, 7, 9, "S", NULL);
  assert_player(game, 0, "AEKNOQT", 5);
  assert(game_get_consecutive_scoreless_turns(game) == 3);
  assert(game_get_player_on_turn_index(game) == 1);

  load_words(game, retains_with_blank_s, 1, "Q", "AEKNOST/BDFGHIL 5/64 2");
  ValidatedMoves *vms = load_move(game, "@J8 ex EQT", false);
  play_move_without_drawing_tiles(validated_moves_get_move(vms, 0), game);
  validated_moves_destroy(vms);
  assert_all_tiles_accounted_for(game);
  assert(game_get_consecutive_scoreless_turns(game) == 3);
  const Rack *rack = player_get_rack(game_get_player(game, 0));
  assert(rack_get_total_letters(rack) == RACK_SIZE);
  // It can draw the larger board's other K.
  assert(rack_get_letter(rack, get_tile(game, "K")) >= 1);
}

// A swap changes the scores of the words both ways through its square, for
// plays beside them in either direction.
static void test_swap_cross_scores(Game *game) {
  const BoardWord words[] = {{6, 9, "A"}, {7, 3, "RETAINs"}, {8, 9, "T"}};
  load_words(game, words, 3, "J", "AEEKOST/ 0/0 0");
  play(game, "@J8 pass", false);
  // Beside the word across, and above and below the one down.
  const Board *board = game_get_board(game);
  assert(board_get_cross_score(board, 7, 10, BOARD_VERTICAL_DIRECTION, 0) ==
         int_to_equity(7));
  assert(board_get_cross_score(board, 5, 9, BOARD_HORIZONTAL_DIRECTION, 0) ==
         int_to_equity(3));
  assert(board_get_cross_score(board, 9, 9, BOARD_HORIZONTAL_DIRECTION, 0) ==
         int_to_equity(3));
}

static bool are_squares_equal(const Square *square, const Square *other) {
  return square_get_letter(square) == square_get_letter(other) &&
         square_get_tile_letter(square) == square_get_tile_letter(other) &&
         square_get_cross_set(square) == square_get_cross_set(other) &&
         square_get_cross_score(square) == square_get_cross_score(other) &&
         square_get_left_extension_set(square) ==
             square_get_left_extension_set(other) &&
         square_get_right_extension_set(square) ==
             square_get_right_extension_set(other) &&
         square_get_anchor(square) == square_get_anchor(other) &&
         square_get_is_cross_word(square) == square_get_is_cross_word(other);
}

// Whether every copy of every square is the same, in all that it holds.
static bool are_boards_identical(const Game *game, const Game *other) {
  const Board *board = game_get_board(game);
  const Board *other_board = game_get_board(other);
  const int num_squares =
      (int)(sizeof(board->squares) / sizeof(board->squares[0]));
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    if (!are_squares_equal(&board->squares[square_idx],
                           &other_board->squares[square_idx])) {
      return false;
    }
  }
  return true;
}

// Unplaying a turn must restore every square of the board, and the rest of the
// game, however the game keeps its backups.
static void assert_unplays(Game *game, const char *move_string,
                           bool draws_tiles) {
  ValidatedMoves *vms = load_move(game, move_string, true);
  const Move *move = validated_moves_get_move(vms, 0);
  Game *before = game_duplicate(game);
  if (draws_tiles) {
    play_move(move, game, NULL);
  } else {
    play_move_without_drawing_tiles(move, game);
  }
  assert(!are_boards_identical(game, before));
  assert_all_tiles_accounted_for(game);
  game_unplay_last_move(game);
  assert(are_boards_identical(game, before));
  assert_games_are_equal(game, before, true);
  for (int player_idx = 0; player_idx < 2; player_idx++) {
    assert(
        racks_are_equal(player_get_rack(game_get_player(game, player_idx)),
                        player_get_rack(game_get_player(before, player_idx))));
  }
  game_destroy(before);
  validated_moves_destroy(vms);
}

static void test_unplay(const Game *start_game) {
  static const char *const moves[] = {"@J8 E6 FE.DBACk/Q", "@J8 pass",
                                      "@J8 ex BQ", "@J8 9C bAD/C", "9C bAD/C"};
  for (size_t idx = 0; idx < sizeof(moves) / sizeof(moves[0]); idx++) {
    Game *game = game_duplicate(start_game);
    load_words(game, retains_with_blank_s, 1, "Q", "ABCDEFS/GHIIJLM 0/64 1");
    game_set_backup_mode(game, BACKUP_MODE_GCG);
    assert_unplays(game, moves[idx], false);
    game_destroy(game);

    game = game_duplicate(start_game);
    load_words(game, retains_with_blank_s, 1, "Q", "ABCDEFS/GHIIJLM 0/64 1");
    game_set_backup_mode(game, BACKUP_MODE_SIMULATION);
    assert_unplays(game, moves[idx], true);
    // As a sim's rollouts do, which for other variants record the squares.
    game_enable_rollout_board_undo(game);
    assert_unplays(game, moves[idx], true);
    assert_unplays(game, moves[idx], true);
    game_destroy(game);
  }
}

static void test_challenge_off(Game *game) {
  load_words(game, retains_with_blank_s, 1, "Q", "ABCDEFS/GHIIJLM 10/64 1");
  char *before = make_cgp((const BoardWord[]){{7, 3, "RETAINS"}}, 1, NULL,
                          "GHIIJLM/ABCDEFQ 64/10 2");
  // The C is upside down in a play under 50 points, so it comes off, and the
  // swap made before it stands.
  ValidatedMoves *vms = load_move(game, "@J8 9C bAD/C", true);
  assert(validated_moves_is_phony(vms, 0));
  const Move *move = validated_moves_get_move(vms, 0);
  Game *game_before = game_duplicate(game);
  game_set_backup_mode(game, BACKUP_MODE_GCG);
  play_move_without_drawing_tiles(move, game);
  play_chooser_challenge_off(game, move);
  game_set_backup_mode(game, BACKUP_MODE_OFF);
  assert_game_matches_cgp(game, before, true);
  assert_same_as_reloaded(game);
  assert_all_tiles_accounted_for(game);
  // The tiles of the play are known, and so is the one taken.
  assert_rack_equals_string(
      game_get_ld(game),
      player_get_known_rack_from_phonies(game_get_player(game, 0)), "ACDQ");
  free(before);

  // Analysis takes the turn for the swap and a pass.
  ValidatedMoves *pass_vms = load_move(game_before, "@J8 pass", false);
  const Move analyzed_move = analyze_get_move_or_pass_if_phony(vms);
  const Move *swap_and_pass = validated_moves_get_move(pass_vms, 0);
  assert(compare_moves_without_equity(&analyzed_move, swap_and_pass, true) ==
         -1);
  assert(move_get_equity(&analyzed_move) == move_get_equity(swap_and_pass));
  validated_moves_destroy(pass_vms);

  // A player who is asked says it is a phony, and has no time to say more.
  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .enable_challenges = true,
      .num_threads = 1,
      .seed = 42,
  };
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  ChallengeDecision decision;
  ErrorStack *error_stack = error_stack_create();
  play_chooser_decide_challenge(play_chooser, game_before, move, &decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(decision.move_is_phony);
  error_stack_destroy(error_stack);
  play_chooser_destroy(play_chooser);
  game_destroy(game_before);
  validated_moves_destroy(vms);
}

static void test_move_identity(Game *game) {
  load_words(game, retains_with_two_blanks, 1, "ZQ", "AEIKOST/ 0/0 0");
  static const char *const moves[IF_ONLY_IDENTITY_MOVES] = {
      "J8 .OAk/I",     "J8 .OAk/E",     "J8 .OaK/E", "@J8 J8 .OAk/I",
      "@H8 J8 .OAk/E", "@J8 J8 .OAk/E", "pass",      "@J8 pass",
      "@H8 pass",      "ex AE",         "@J8 ex AE", "@H8 ex AE",
  };
  ValidatedMoves *vms[IF_ONLY_IDENTITY_MOVES];
  for (int idx = 0; idx < IF_ONLY_IDENTITY_MOVES; idx++) {
    vms[idx] = load_move(game, moves[idx], true);
  }
  const Rack *rack = player_get_rack(game_get_player(game, 0));
  for (int first = 0; first < IF_ONLY_IDENTITY_MOVES; first++) {
    for (int second = 0; second < IF_ONLY_IDENTITY_MOVES; second++) {
      const Move *move = validated_moves_get_move(vms[first], 0);
      const Move *other = validated_moves_get_move(vms[second], 0);
      const int order = compare_moves_without_equity(move, other, true);
      const int reverse = compare_moves_without_equity(other, move, true);
      // A sim gives up on one of two plays that are as good as the same, which
      // a pass or an exchange is not with another swap or none.
      if (move_get_type(move) != GAME_EVENT_TILE_PLACEMENT_MOVE &&
          move_get_type(other) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
        assert(play_dominance_same_future(game, move, other) ==
               (first == second));
      }
      if (first == second) {
        assert(order == -1);
        continue;
      }
      // Two moves always have one order.
      assert(order != -1 && reverse == 1 - order);
      if (if_only_move_compare(move_get_if_only(move),
                               move_get_if_only(other)) != -1) {
        assert(move_get_similarity_key(move, rack) !=
               move_get_similarity_key(other, rack));
      }
    }
  }
  for (int idx = 0; idx < IF_ONLY_IDENTITY_MOVES; idx++) {
    validated_moves_destroy(vms[idx]);
  }

  // The same tiles, of which another is the fake blank, or stands for another
  // letter.
  load_words(game, retains_with_two_blanks, 1, "ZQ", "?AEKOST/ 0/0 0");
  static const char *const same_tiles[IF_ONLY_SAME_TILES_MOVES] = {
      "J8 .oAk/?E", "J8 .oAk/E?", "J8 .eAk/?O", "J8 .eAk/O?"};
  uint64_t keys[IF_ONLY_SAME_TILES_MOVES];
  for (int idx = 0; idx < IF_ONLY_SAME_TILES_MOVES; idx++) {
    ValidatedMoves *same_vms = load_move(game, same_tiles[idx], true);
    const Move *move = validated_moves_get_move(same_vms, 0);
    keys[idx] = move_get_similarity_key(
        move, player_get_rack(game_get_player(game, 0)));
    assert(keys[idx] != 0);
    validated_moves_destroy(same_vms);
    for (int other_idx = 0; other_idx < idx; other_idx++) {
      assert(keys[idx] != keys[other_idx]);
    }
  }
}

// What is known of a rack in play: the tile taken in a swap, until it is
// played, thrown in or the move is undone.
static void test_known_tiles(Game *game) {
  load_words(game, retains_with_blank_s, 1, "Q", "ABCDEFS/GHIIJLM 10/64 0");
  const LetterDistribution *ld = game_get_ld(game);
  const Rack *known =
      player_get_known_rack_from_phonies(game_get_player(game, 0));
  static const struct {
    const char *move;
    const char *known_after;
  } cases[] = {
      {"@J8 pass", "Q"},         {"@J8 ex ABC", ""}, {"@J8 9C BAD", "Q"},
      {"@J8 E6 FE.DBACk/Q", ""}, {"pass", ""},
  };
  const int num_cases = (int)(sizeof(cases) / sizeof(cases[0]));
  for (int case_idx = 0; case_idx < num_cases; case_idx++) {
    ValidatedMoves *vms = load_move(game, cases[case_idx].move, true);
    assert(rack_is_empty(known));
    game_set_backup_mode(game, BACKUP_MODE_SIMULATION);
    play_move(validated_moves_get_move(vms, 0), game, NULL);
    game_set_backup_mode(game, BACKUP_MODE_OFF);
    assert_rack_equals_string(ld, known, cases[case_idx].known_after);
    // What is known goes with a copy of the game.
    Game *copy = game_duplicate(game);
    assert(racks_are_equal(
        known, player_get_known_rack_from_phonies(game_get_player(copy, 0))));
    game_destroy(copy);
    game_unplay_last_move(game);
    assert(rack_is_empty(known));
    validated_moves_destroy(vms);
  }
}

static void test_other_variants_have_none(void) {
  Config *config = config_create_or_die(IF_ONLY_SETTINGS "-var classic");
  Game *game = config_game_create(config);
  load_words(game, retains_with_blank_s, 1, NULL, "AEKNOST/ 0/0 0");
  assert(get_score(game, "J8 .OAK", "J8 (s)OAK") > 0);
  assert_move_error(game, "K8 OAk/T", true,
                    ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_NOT_ALLOWED);
  assert_move_error(game, "@J8 pass", true,
                    ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_NOT_ALLOWED);
  assert_cgp_error(game, retains_with_blank_s, 1, "Q", "/ 0/0 0",
                   ERROR_STATUS_CGP_PARSE_INVALID_NUMBER_OF_BOARD_ROWS);
  game_destroy(game);
  config_destroy(config);
}

// How many of the plays checked had each part of If Only.
typedef struct PlayCounts {
  int real_blanks;
  int flips;
  int flips_beside_blanks;
  int swaps;
  int swaps_with_flips;
  int swaps_with_exchanges;
  int swaps_with_passes;
} PlayCounts;

// Checks that the generated move is legal in game, and is read as the same move
// with the same score, and equity if it was sorted by that.
static void assert_generated_move(const Game *game, const Move *move,
                                  move_sort_t sort_type, PlayCounts *counts) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_ucgi_move(sb, move, game_get_board(game),
                               game_get_ld(game));
  const IfOnlyMove if_only = move_get_if_only(move);
  const char *blanks = strchr(string_builder_peek(sb), '/');
  const bool has_real_blank = blanks != NULL && strchr(blanks, '?') != NULL;
  counts->real_blanks += has_real_blank ? 1 : 0;
  if (if_only_move_has_flip(if_only)) {
    counts->flips++;
    counts->flips_beside_blanks += has_real_blank ? 1 : 0;
  }
  if (if_only_move_has_swap(if_only)) {
    counts->swaps++;
    counts->swaps_with_flips += if_only_move_has_flip(if_only) ? 1 : 0;
    counts->swaps_with_exchanges +=
        move_get_type(move) == GAME_EVENT_EXCHANGE ? 1 : 0;
    counts->swaps_with_passes += move_get_type(move) == GAME_EVENT_PASS ? 1 : 0;
  }
  ValidatedMoves *vms = load_move(game, string_builder_peek(sb), false);
  const Move *read_move = validated_moves_get_move(vms, 0);
  assert(compare_moves_without_equity(move, read_move, true) == -1);
  assert(sort_type == MOVE_SORT_SCORE ||
         move_get_equity(move) == move_get_equity(read_move));
  assert(move_get_if_only(move).names_blanks ==
         move_get_if_only(read_move).names_blanks);
  validated_moves_destroy(vms);
  string_builder_destroy(sb);
}

// Fills move_list with the moves of game, best first, which must all differ.
static void generate_sorted(const Game *game, move_record_t record_type,
                            move_sort_t sort_type, Equity margin,
                            MoveList *move_list) {
  const MoveGenArgs args = {.game = game,
                            .move_list = move_list,
                            .move_record_type = record_type,
                            .move_sort_type = sort_type,
                            .eq_margin_movegen = margin,
                            .target_equity = EQUITY_MAX_VALUE};
  generate_moves(&args);
  move_list_sort_moves(move_list);
  for (int move_idx = 1; move_idx < move_list_get_count(move_list);
       move_idx++) {
    assert(compare_moves(move_list_get_move(move_list, move_idx - 1),
                         move_list_get_move(move_list, move_idx), true) == 1);
  }
}

// Makes plain, a game of the variant's words without If Only, have the board,
// racks and bag of game.
static void copy_position(Game *plain, const Game *game) {
  board_copy(game_get_board(plain), game_get_board(game));
  bag_copy(game_get_bag(plain), game_get_bag(game));
  game_set_player_on_turn_index(plain, game_get_player_on_turn_index(game));
  for (int player_index = 0; player_index < 2; player_index++) {
    rack_copy(player_get_rack(game_get_player(plain, player_index)),
              player_get_rack(game_get_player(game, player_index)));
  }
}

// Adds to reference the plays of plain, a game after swap, that flip a tile.
// They are found another way than MAGPIE does it: for each tile, as the plays
// of the rack with a blank instead of it.
static void add_reference_flips(const Game *plain, IfOnlyMove swap,
                                move_sort_t sort_type, MoveList *move_list,
                                MoveList *reference) {
  Rack *rack = player_get_rack(
      game_get_player(plain, game_get_player_on_turn_index(plain)));
  for (int ml = 1; ml < ld_get_size(game_get_ld(plain)); ml++) {
    if (rack_get_letter(rack, ml) == 0) {
      continue;
    }
    rack_take_letter(rack, (MachineLetter)ml);
    rack_add_letter(rack, BLANK_MACHINE_LETTER);
    generate_sorted(plain, MOVE_RECORD_ALL, sort_type, 0, move_list);
    for (int move_idx = 0; move_idx < move_list_get_count(move_list);
         move_idx++) {
      Move move = *move_list_get_move(move_list, move_idx);
      if (move_get_type(&move) != GAME_EVENT_TILE_PLACEMENT_MOVE ||
          move_get_score(&move) < int_to_equity(IF_ONLY_MIN_FLIP_SCORE)) {
        continue;
      }
      for (int tile_idx = 0; tile_idx < move_get_tiles_length(&move);
           tile_idx++) {
        if (get_is_blanked(move_get_tile(&move, tile_idx))) {
          IfOnlyMove flip = swap;
          flip.flipped_tile = (MachineLetter)ml;
          flip.flipped_index = (uint8_t)tile_idx;
          move_set_if_only(&move, flip);
          move_list_add_move(reference, &move);
        }
      }
    }
    rack_take_letter(rack, BLANK_MACHINE_LETTER);
    rack_add_letter(rack, (MachineLetter)ml);
  }
}

// Fills reference with the moves of game, best first, from the ones of plain.
static void find_reference_moves(const Game *game, Game *plain,
                                 move_sort_t sort_type, MoveList *move_list,
                                 MoveList *reference) {
  move_list_reset(reference);
  const int on_turn = game_get_player_on_turn_index(game);
  const Board *board = game_get_board(game);
  for (int square = -1; square < BOARD_DIM * BOARD_DIM; square++) {
    const int row = square / BOARD_DIM;
    const int col = square % BOARD_DIM;
    copy_position(plain, game);
    IfOnlyMove swap = {0};
    if (square >= 0) {
      swap = (IfOnlyMove){
          .swap_taken_tile = board_get_tile_under_fake_blank(board, row, col),
          .swap_given_tile =
              get_unblanked_machine_letter(board_get_letter(board, row, col)),
          .swap_row = (uint8_t)row,
          .swap_col = (uint8_t)col};
      if (!if_only_move_has_swap(swap) ||
          rack_get_letter(player_get_rack(game_get_player(game, on_turn)),
                          swap.swap_given_tile) == 0) {
        continue;
      }
      if_only_play_swap(swap, plain, on_turn, true);
    }
    generate_sorted(plain, MOVE_RECORD_ALL, sort_type, 0, move_list);
    for (int move_idx = 0; move_idx < move_list_get_count(move_list);
         move_idx++) {
      Move move = *move_list_get_move(move_list, move_idx);
      move_set_if_only(&move, swap);
      move_list_add_move(reference, &move);
    }
    add_reference_flips(plain, swap, sort_type, move_list, reference);
  }
  move_list_sort_moves(reference);
}

// Checks the moves of game that each way of recording them gives: all of them
// against the reference moves, and the best and the ones close to it against
// all.
static void assert_generated_moves(const Game *game, Game *plain,
                                   move_sort_t sort_type, MoveList *move_list,
                                   MoveList *reference) {
  find_reference_moves(game, plain, sort_type, move_list, reference);
  generate_sorted(game, MOVE_RECORD_ALL, sort_type, 0, move_list);
  const int num_moves = move_list_get_count(reference);
  assert(num_moves < move_list_get_capacity(reference));
  assert(move_list_get_count(move_list) == num_moves);
  for (int move_idx = 0; move_idx < num_moves; move_idx++) {
    assert(compare_moves(move_list_get_move(move_list, move_idx),
                         move_list_get_move(reference, move_idx), true) == -1);
  }
  generate_sorted(game, MOVE_RECORD_BEST, sort_type, 0, move_list);
  assert(move_list_get_count(move_list) == 1);
  const Move *best_move = move_list_get_move(reference, 0);
  assert(compare_moves(move_list_get_move(move_list, 0), best_move, true) ==
         -1);
  // With a target, the move must be above it when the best is, and only then.
  for (int above = 0; above <= 1; above++) {
    if (move_get_equity(best_move) == EQUITY_PASS_VALUE) {
      break;
    }
    const Equity target = move_get_equity(best_move) - above;
    const MoveGenArgs args = {.game = game,
                              .move_list = move_list,
                              .move_record_type = MOVE_RECORD_BEST,
                              .move_sort_type = sort_type,
                              .target_equity = target};
    generate_moves(&args);
    assert((move_get_equity(move_list_get_move(move_list, 0)) > target) ==
           (above == 1));
  }
  const Equity margin = int_to_equity(12);
  generate_sorted(game, MOVE_RECORD_WITHIN_X_EQUITY_OF_BEST, sort_type, margin,
                  move_list);
  int num_close_moves = 0;
  while (num_close_moves < num_moves &&
         (move_get_equity(best_move) == EQUITY_PASS_VALUE ||
          move_get_equity(move_list_get_move(reference, num_close_moves)) >=
              move_get_equity(best_move) - margin)) {
    num_close_moves++;
  }
  assert(move_list_get_count(move_list) == num_close_moves);
  for (int move_idx = 0; move_idx < num_close_moves; move_idx++) {
    assert(compare_moves(move_list_get_move(move_list, move_idx),
                         move_list_get_move(reference, move_idx), true) == -1);
  }
}

// Plays games of MAGPIE's best plays, checking the moves it generates on each
// turn: that they are legal ones of the game, written as they are read, and
// unless plain_settings is NULL, that none is missing. Those are of a game
// without If Only.
static void test_generation(const char *settings, const char *plain_settings) {
  Config *config = config_create_or_die(settings);
  Config *plain_config =
      config_create_or_die(plain_settings == NULL ? settings : plain_settings);
  Game *plain = config_game_create(plain_config);
  Game *game = config_game_create(config);
  MoveList *move_list = move_list_create(IF_ONLY_MOST_PLAYS);
  MoveList *reference = move_list_create(IF_ONLY_MOST_PLAYS);
  MoveList *best_list = move_list_create(1);
  BestMoveCarry *carry = best_move_carry_create(64, true);
  PlayCounts counts = {0};
  for (int game_idx = 0; game_idx < IF_ONLY_TEST_GAMES; game_idx++) {
    game_reset(game);
    game_seed(game, 100 + (uint64_t)game_idx);
    draw_starting_racks(game);
    while (!game_over(game)) {
      const Rack *rack = player_get_rack(
          game_get_player(game, game_get_player_on_turn_index(game)));
      if (plain_settings != NULL &&
          rack_get_letter(rack, BLANK_MACHINE_LETTER) <=
              IF_ONLY_MOST_BLANKS_CHECKED) {
        assert_generated_moves(game, plain, MOVE_SORT_EQUITY, move_list,
                               reference);
        assert_generated_moves(game, plain, MOVE_SORT_SCORE, move_list,
                               reference);
      }
      generate_sorted(game, MOVE_RECORD_ALL, MOVE_SORT_EQUITY, 0, move_list);
      const int num_moves = move_list_get_count(move_list);
      // The best, and some of the rest.
      for (int move_idx = 0; move_idx < num_moves;
           move_idx += move_idx < IF_ONLY_TEST_PLAYS
                           ? 1
                           : 1 + num_moves / IF_ONLY_TEST_PLAYS) {
        assert_generated_move(game, move_list_get_move(move_list, move_idx),
                              MOVE_SORT_EQUITY, &counts);
      }
      // The best is the same with the best plays of the turns before to start
      // from.
      const Move *best_move =
          get_top_equity_move_with_carry(game, best_list, carry);
      assert(compare_moves(best_move, move_list_get_move(move_list, 0), true) ==
             -1);
      play_move(best_move, game, NULL);
      assert_all_tiles_accounted_for(game);
    }
  }
  assert(counts.real_blanks > 0 && counts.flips > 0 && counts.swaps > 0);
  assert(counts.swaps_with_flips > 0 && counts.swaps_with_exchanges > 0);
  // Which one game may not have.
  assert(IF_ONLY_TEST_GAMES == 1 ||
         (counts.flips_beside_blanks > 0 && counts.swaps_with_passes > 0));
  best_move_carry_destroy(carry);
  move_list_destroy(best_list);
  move_list_destroy(reference);
  move_list_destroy(move_list);
  game_destroy(plain);
  config_destroy(plain_config);
  game_destroy(game);
  config_destroy(config);
}

// What a sim remembers of a board for its PAT terms must not serve a board with
// the same letters but other tiles under its fake blanks, which leave other
// tiles unseen.
static void test_pat_board_cache(void) {
  Config *config =
      config_create_or_die(IF_ONLY_WMP_SETTINGS "-var ifonly -pat CSW21");
  Game *game = config_game_create(config);
  MoveList *move_list = move_list_create(IF_ONLY_MOST_PLAYS);
  MoveList *expected = move_list_create(IF_ONLY_MOST_PLAYS);
  PATBoardCache *kept_cache = pat_board_cache_create();
  static const char *const tiles_under[] = {"ZQ", "EE", "AO", "QZ", "ZQ"};
  const int num_boards = (int)(sizeof(tiles_under) / sizeof(tiles_under[0]));
  for (int board_idx = 0; board_idx < num_boards; board_idx++) {
    load_words(game, retains_with_two_blanks, 1, tiles_under[board_idx],
               "BDEGLUV/ 0/0 0");
    Player *player = game_get_player(game, 0);
    PATBoardCache *new_cache = pat_board_cache_create();
    player_set_pat_board_cache(player, new_cache);
    generate_sorted(game, MOVE_RECORD_ALL, MOVE_SORT_EQUITY, 0, expected);
    player_set_pat_board_cache(player, kept_cache);
    generate_sorted(game, MOVE_RECORD_ALL, MOVE_SORT_EQUITY, 0, move_list);
    player_set_pat_board_cache(player, NULL);
    pat_board_cache_destroy(new_cache);
    const int num_moves = move_list_get_count(expected);
    assert(move_list_get_count(move_list) == num_moves);
    for (int move_idx = 0; move_idx < num_moves; move_idx++) {
      const Move *move = move_list_get_move(move_list, move_idx);
      const Move *expected_move = move_list_get_move(expected, move_idx);
      assert(compare_moves(move, expected_move, true) == -1);
      assert(move_get_equity(move) == move_get_equity(expected_move));
    }
  }
  pat_board_cache_destroy(kept_cache);
  move_list_destroy(expected);
  move_list_destroy(move_list);
  game_destroy(game);
  config_destroy(config);
}

// Checks the plays with a flip found with a lexicon of alphagrams, which are in
// every order of their tiles, in one position.
static void test_alphagram_flips(void) {
  Config *config = config_create_or_die(LONIFY_ALPHA_SETTINGS);
  Config *plain_config = config_create_or_die(WORDSMOG_ALPHA_SETTINGS);
  Game *game = config_game_create(config);
  Game *plain = config_game_create(plain_config);
  MoveList *move_list = move_list_create(IF_ONLY_MOST_PLAYS);
  MoveList *reference = move_list_create(IF_ONLY_MOST_PLAYS);
  load_words(game, retains_with_blank_s, 1, "Q", "EEELLLT/ 0/64 0");
  copy_position(plain, game);
  move_list_reset(reference);
  add_reference_flips(plain, (IfOnlyMove){0}, MOVE_SORT_SCORE, move_list,
                      reference);
  move_list_sort_moves(reference);
  generate_sorted(game, MOVE_RECORD_ALL, MOVE_SORT_SCORE, 0, move_list);
  const int num_flips = move_list_get_count(reference);
  assert(num_flips > 0 && num_flips < IF_ONLY_MOST_PLAYS);
  int flip_idx = 0;
  for (int move_idx = 0; move_idx < move_list_get_count(move_list);
       move_idx++) {
    const Move *move = move_list_get_move(move_list, move_idx);
    if (if_only_move_has_flip(move_get_if_only(move))) {
      assert(flip_idx < num_flips);
      assert(compare_moves(move, move_list_get_move(reference, flip_idx),
                           true) == -1);
      flip_idx++;
    }
  }
  assert(flip_idx == num_flips);
  move_list_destroy(reference);
  move_list_destroy(move_list);
  game_destroy(plain);
  game_destroy(game);
  config_destroy(plain_config);
  config_destroy(config);
}

// Whether two plays without a real blank put the same tiles on the same
// squares, in any order, and flip the same one.
static bool are_arrangements(const Move *move, const Move *other,
                             const LetterDistribution *ld) {
  if (move_get_row_start(move) != move_get_row_start(other) ||
      move_get_col_start(move) != move_get_col_start(other) ||
      move_get_tiles_length(move) != move_get_tiles_length(other)) {
    return false;
  }
  Rack tiles;
  Rack other_tiles;
  rack_set_dist_size_and_reset(&tiles, ld_get_size(ld));
  rack_set_dist_size_and_reset(&other_tiles, ld_get_size(ld));
  for (int tile_idx = 0; tile_idx < move_get_tiles_length(move); tile_idx++) {
    move_add_tile_to_rack(move, tile_idx, &tiles);
    move_add_tile_to_rack(other, tile_idx, &other_tiles);
  }
  return racks_are_equal(&tiles, &other_tiles) &&
         move_get_if_only(move).flipped_tile ==
             move_get_if_only(other).flipped_tile;
}

// The best of the arrangements that score enough, found by trying them all.
typedef struct BruteForceBest {
  int num_squares;
  bool found;
  WordsmogArrangement best;
} BruteForceBest;

static void keep_better_arrangement(void *context,
                                    const WordsmogArrangement *arrangement) {
  BruteForceBest *brute_force = context;
  const Equity equity = arrangement->score + arrangement->adjustment;
  const Equity best_equity =
      brute_force->best.score + brute_force->best.adjustment;
  bool is_better = !brute_force->found || equity > best_equity;
  if (!is_better && equity == best_equity) {
    is_better = arrangement->score > brute_force->best.score ||
                (arrangement->score == brute_force->best.score &&
                 memcmp(arrangement->tiles, brute_force->best.tiles,
                        (size_t)brute_force->num_squares) < 0);
  }
  if (is_better) {
    brute_force->best = *arrangement;
    brute_force->found = true;
  }
}

// The best arrangement that scores enough, for random squares and tiles whose
// best arrangement often doesn't.
static void test_best_arrangement_scoring(void) {
  XoshiroPRNG *prng = prng_create(11);
  int num_other_arrangements = 0;
  for (int try_idx = 0; try_idx < IF_ONLY_TEST_ARRANGEMENTS; try_idx++) {
    const int num_squares = 3 + (int)prng_get_random_number(prng, 3);
    WordsmogSquare squares[WORDSMOG_MAX_TILES];
    for (int square_idx = 0; square_idx < num_squares; square_idx++) {
      squares[square_idx] = (WordsmogSquare){
          // The letters are 1 to 8.
          .cross_set = prng_get_random_number(prng, 4) == 0
                           ? 2 * prng_get_random_number(prng, 256)
                           : 0x1FE,
          .coefficient = 1 + (int)prng_get_random_number(prng, 3),
          .vowel_adjustment = -(Equity)prng_get_random_number(prng, 6) * 1000};
    }
    WordsmogTiles tiles = {.vowels = 2 * prng_get_random_number(prng, 256)};
    for (int tile_idx = 0; tile_idx < num_squares - 1; tile_idx++) {
      const MachineLetter ml =
          (MachineLetter)(1 + prng_get_random_number(prng, 8));
      int letter_idx = 0;
      while (letter_idx < tiles.num_letters && tiles.letters[letter_idx] < ml) {
        letter_idx++;
      }
      if (letter_idx == tiles.num_letters || tiles.letters[letter_idx] != ml) {
        for (int later_idx = tiles.num_letters; later_idx > letter_idx;
             later_idx--) {
          tiles.letters[later_idx] = tiles.letters[later_idx - 1];
          tiles.counts[later_idx] = tiles.counts[later_idx - 1];
          tiles.scores[later_idx] = tiles.scores[later_idx - 1];
        }
        tiles.letters[letter_idx] = ml;
        tiles.counts[letter_idx] = 0;
        tiles.scores[letter_idx] = int_to_equity(ml);
        tiles.num_letters++;
      }
      tiles.counts[letter_idx]++;
    }
    tiles.num_blanks = 1;
    wordsmog_tiles_prepare(&tiles);
    tiles.blank_letters = 2 * (1 + prng_get_random_number(prng, 255));
    WordsmogArrangement best;
    if (!wordsmog_best_arrangement(squares, num_squares, &tiles, &best)) {
      continue;
    }
    const Equity min_score = best.score + int_to_equity(1);
    BruteForceBest brute_force = {.num_squares = num_squares};
    wordsmog_visit_arrangements(squares, num_squares, &tiles, min_score,
                                keep_better_arrangement, &brute_force);
    const bool found = wordsmog_best_arrangement_scoring(
        squares, num_squares, &tiles, min_score, &best);
    assert(found == brute_force.found);
    if (found) {
      num_other_arrangements++;
      assert(best.score == brute_force.best.score);
      assert(best.adjustment == brute_force.best.adjustment);
      assert(memcmp(best.tiles, brute_force.best.tiles, (size_t)num_squares) ==
             0);
    }
  }
  assert(num_other_arrangements > IF_ONLY_TEST_ARRANGEMENTS / 20);
  prng_destroy(prng);
}

// On the opening turn a vowel beside a premium square costs equity, so the best
// order of some tiles can be one that scores too little for a flip when another
// scores enough. With a wordmap, which gives one order of each choice of tiles
// for a placement, that must be the best that scores enough. The word graph
// gives every order.
static void test_opening_flips(void) {
  Config *config = config_create_or_die(LONIFY_WMP_SETTINGS);
  Config *graph_config = config_create_or_die(LONIFY_ALPHA_SETTINGS);
  MoveList *move_list = move_list_create(IF_ONLY_MOST_PLAYS);
  MoveList *graph_list = move_list_create(IF_ONLY_MOST_PLAYS);
  int num_flips = 0;
  for (int bingo_bonus = 30; bingo_bonus <= 44; bingo_bonus += 2) {
    char *command = get_formatted_string("set -bb %d", bingo_bonus);
    load_and_exec_config_or_die(config, command);
    load_and_exec_config_or_die(graph_config, command);
    free(command);
    Game *game = config_game_create(config);
    Game *graph_game = config_game_create(graph_config);
    load_words(game, NULL, 0, NULL, "EEEFLLT/ 0/0 0");
    load_words(graph_game, NULL, 0, NULL, "EEEFLLT/ 0/0 0");
    generate_sorted(game, MOVE_RECORD_ALL, MOVE_SORT_EQUITY, 0, move_list);
    generate_sorted(graph_game, MOVE_RECORD_ALL, MOVE_SORT_EQUITY, 0,
                    graph_list);
    for (int move_idx = 0; move_idx < move_list_get_count(move_list);
         move_idx++) {
      const Move *move = move_list_get_move(move_list, move_idx);
      if (!if_only_move_has_flip(move_get_if_only(move))) {
        continue;
      }
      num_flips++;
      // The best that the graph has must be the same.
      const Move *best = NULL;
      for (int graph_idx = 0; best == NULL; graph_idx++) {
        assert(graph_idx < move_list_get_count(graph_list));
        const Move *graph_move = move_list_get_move(graph_list, graph_idx);
        if (if_only_move_has_flip(move_get_if_only(graph_move)) &&
            are_arrangements(move, graph_move, game_get_ld(game))) {
          best = graph_move;
        }
      }
      assert(compare_moves_without_equity(move, best, true) == -1);
    }
    // And there must be one for each that the graph has.
    for (int graph_idx = 0; graph_idx < move_list_get_count(graph_list);
         graph_idx++) {
      const Move *graph_move = move_list_get_move(graph_list, graph_idx);
      bool found = !if_only_move_has_flip(move_get_if_only(graph_move));
      for (int move_idx = 0; !found; move_idx++) {
        assert(move_idx < move_list_get_count(move_list));
        const Move *move = move_list_get_move(move_list, move_idx);
        found = if_only_move_has_flip(move_get_if_only(move)) &&
                are_arrangements(move, graph_move, game_get_ld(game));
      }
    }
    game_destroy(graph_game);
    game_destroy(game);
  }
  assert(num_flips > 0);
  move_list_destroy(graph_list);
  move_list_destroy(move_list);
  config_destroy(graph_config);
  config_destroy(config);
}

static void test_lonify(const char *settings) {
  Config *config = config_create_or_die(settings);
  Game *game = config_game_create(config);
  // Any order of the letters is a word, and the rest is If Only.
  const BoardWord words[] = {{7, 3, "SNIATEr"}};
  load_words(game, words, 1, "V", "ACEHKRT/ 0/64 0");
  const int score_before = get_score(game, "J8 .KAE", "J8 (r)KAE");
  assert(get_score(game, "@J8 J8 .KAE", "@J8 J8 (R)KAE") == score_before + 1);
  assert_move_error(game, "J8 .KKK", false,
                    ERROR_STATUS_MOVE_VALIDATION_TILES_PLAYED_NOT_IN_RACK);
  assert_move_error(game, "J8 .CTK", false,
                    ERROR_STATUS_MOVE_VALIDATION_PHONY_WORD_FORMED);
  assert_move_error(game, "J8 .KAe/H", false,
                    ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_SCORE_TOO_LOW);
  play(game, "@J8 J8 .KAe/V", true);
  assert_on_board(game, 7, 9, "R", NULL);
  assert_on_board(game, 10, 9, "e", "V");
  game_destroy(game);
  config_destroy(config);
}

static char *get_config_gcg(const Config *config) {
  StringBuilder *sb = string_builder_create();
  string_builder_add_gcg(sb, config_get_ld(config),
                         config_get_game_history(config), false);
  return string_builder_dump_and_destroy(sb, NULL);
}

static void load_config_words(Config *config, const BoardWord *words,
                              int num_words, const char *blanks,
                              const char *rest) {
  char *cgp = make_cgp(words, num_words, blanks, rest);
  char *command = get_formatted_string("cgp %s", cgp);
  load_and_exec_config_or_die(config, command);
  free(command);
  free(cgp);
}

// The game's board and blanks, as a CGP starts with them. The caller frees it.
static char *get_board_string(const Game *game) {
  char *cgp = game_get_cgp(game, false);
  char *board = cut_off_after_first_char(cgp, ' ');
  free(cgp);
  return board;
}

static void assert_at_event(const Config *config, int num_events,
                            const char *expected_cgp) {
  assert(game_history_get_num_played_events(config_get_game_history(config)) ==
         num_events);
  assert_game_matches_cgp(config_get_game(config), expected_cgp, false);
  assert_same_as_reloaded(config_get_game(config));
}

typedef struct IfOnlyTurn {
  // Of the player on turn, or NULL to keep the one they have.
  const char *rack;
  const char *command;
  // Part of the GCG line that the turn is written as.
  const char *gcg_move;
} IfOnlyTurn;

// A game in which a swap starts a play with a flip, one that comes off, and a
// pass.

static const IfOnlyTurn if_only_turns[] = {
    {"ABCDEFS", "commit @J8 E6 FE.DBACk/Q", " @J8 E6 FE.DBACk/Q +"},
    {"HKOORTX", "commit @E13 J8 .Oh/X", " @E13 J8 .Oh/X +"},
    {NULL, "challenge", " -- -"},
    {"AEIRTVY", "cnote @H8 pass I takes the Z", " @H8 - +0 "},
    {"HOOQRTX", "commit J8 .OOTH", " J8 .OOTH +"},
    {"AERTYZ?", "commit 11E .Zy/?", " 11E .Zy/? +"},
    {"QRXAAEI", "commit ex QA", " -QA +0 "},
};

enum {
  NUM_IF_ONLY_TURNS = (int)(sizeof(if_only_turns) / sizeof(if_only_turns[0]))
};

// A game entered with commands, taken back and played again, and written as a
// GCG and read again, must have the same positions each time.
static void test_commands_and_gcg(void) {
  Config *config = config_create_or_die(IF_ONLY_SETTINGS "-var ifonly");
  load_config_words(config, retains_with_two_blanks, 1, "ZQ",
                    "ABCDEFS/ 0/64 0");
  char *boards[NUM_IF_ONLY_TURNS + 1];
  boards[0] = get_board_string(config_get_game(config));
  for (int turn_idx = 0; turn_idx < NUM_IF_ONLY_TURNS; turn_idx++) {
    const IfOnlyTurn *turn = &if_only_turns[turn_idx];
    if (turn->rack != NULL) {
      char *command = get_formatted_string("rack %s", turn->rack);
      load_and_exec_config_or_die(config, command);
      free(command);
    }
    load_and_exec_config_or_die(config, turn->command);
    boards[turn_idx + 1] = get_board_string(config_get_game(config));
  }
  const Game *game = config_get_game(config);
  assert_on_board(game, 7, 7, "I", NULL);
  assert_on_board(game, 7, 9, "S", NULL);
  assert_on_board(game, 12, 4, "K", NULL);

  // The racks are of the turn to come, which the history now has.
  char *cgps[NUM_IF_ONLY_TURNS + 1];
  for (int num_events = NUM_IF_ONLY_TURNS; num_events >= 0; num_events--) {
    char *command = get_formatted_string("goto %d", num_events);
    load_and_exec_config_or_die(config, command);
    free(command);
    cgps[num_events] = game_get_cgp(config_get_game(config), false);
    char *board = get_board_string(config_get_game(config));
    assert_strings_equal(board, boards[num_events]);
    free(board);
    free(boards[num_events]);
  }

  // The GCG has the moves as they were typed, and the same positions again when
  // it is read, which it is after a game of another variant.
  char *gcg = get_config_gcg(config);
  assert(strstr(gcg, "#game-type ifonly\n") != NULL);
  for (int turn_idx = 0; turn_idx < NUM_IF_ONLY_TURNS; turn_idx++) {
    assert(strstr(gcg, if_only_turns[turn_idx].gcg_move) != NULL);
  }
  load_and_exec_config_or_die(config, "set -var classic");
  assert(test_parse_gcg_string(gcg, config, config_get_game_history(config)) ==
         ERROR_STATUS_SUCCESS);
  char *gcg_again = get_config_gcg(config);
  assert_strings_equal(gcg, gcg_again);
  free(gcg_again);
  load_and_exec_config_or_die(config, "goto end");

  for (int num_events = NUM_IF_ONLY_TURNS - 1; num_events >= 0; num_events--) {
    load_and_exec_config_or_die(config, "previous");
    assert_at_event(config, num_events, cgps[num_events]);
  }
  for (int num_events = 1; num_events <= NUM_IF_ONLY_TURNS; num_events++) {
    load_and_exec_config_or_die(config, "next");
    assert_at_event(config, num_events, cgps[num_events]);
  }
  for (int num_events = 0; num_events <= NUM_IF_ONLY_TURNS; num_events++) {
    free(cgps[num_events]);
  }
  free(gcg);
  config_destroy(config);
}

// Games of the turns that score the most, up to max_turns, entered with
// commands: each turn must score what it was generated with and leave a game
// that is the same as one loaded from its CGP, and the GCG must have the same
// games.
static void test_games(const char *settings, int num_games, int max_turns) {
  Config *config = config_create_or_die(settings);
  Config *other_config = config_create_or_die(settings);
  MoveList *move_list = move_list_create(1);
  PlayCounts counts = {0};
  for (int game_idx = 0; game_idx < num_games; game_idx++) {
    load_and_exec_config_or_die(config, "newgame");
    game_seed(config_get_game(config), 7 + (uint64_t)game_idx);
    for (int turn_idx = 0; turn_idx < max_turns &&
                           game_get_game_end_reason(config_get_game(config)) ==
                               GAME_END_REASON_NONE;
         turn_idx++) {
      const Game *game = config_get_game(config);
      const int on_turn = game_get_player_on_turn_index(game);
      if (rack_get_total_letters(
              player_get_rack(game_get_player(game, on_turn))) < RACK_SIZE &&
          bag_get_letters(game_get_bag(game)) > 0) {
        load_and_exec_config_or_die(config, "rrack");
      }
      generate_sorted(game, MOVE_RECORD_BEST, MOVE_SORT_SCORE, 0, move_list);
      const Move *move = move_list_get_move(move_list, 0);
      assert_generated_move(game, move, MOVE_SORT_SCORE, &counts);
      StringBuilder *command = string_builder_create();
      string_builder_add_string(command, "commit ");
      string_builder_add_ucgi_move(command, move, game_get_board(game),
                                   game_get_ld(game));
      load_and_exec_config_or_die(config, string_builder_peek(command));
      string_builder_destroy(command);
      assert_all_tiles_accounted_for(config_get_game(config));
      assert_same_as_reloaded(config_get_game(config));
    }
    char *gcg = get_config_gcg(config);
    assert(test_parse_gcg_string(gcg, other_config,
                                 config_get_game_history(other_config)) ==
           ERROR_STATUS_SUCCESS);
    char *other_gcg = get_config_gcg(other_config);
    assert_strings_equal(gcg, other_gcg);
    free(other_gcg);
    free(gcg);
    load_and_exec_config_or_die(other_config, "goto end");
    const int num_events =
        game_history_get_num_events(config_get_game_history(config));
    for (int event_idx = 0; event_idx < num_events; event_idx++) {
      char *command = get_formatted_string("goto %d", event_idx);
      load_and_exec_config_or_die(config, command);
      load_and_exec_config_or_die(other_config, command);
      free(command);
      assert_games_are_equal(config_get_game(config),
                             config_get_game(other_config), true);
      assert_same_as_reloaded(config_get_game(config));
    }
  }
  assert(counts.flips > num_games && counts.swaps > 0);
  move_list_destroy(move_list);
  config_destroy(other_config);
  config_destroy(config);
}

static void assert_gcg_status(Config *config, const char *variant,
                              const char *lines, error_code_t expected) {
  char *cgp =
      make_cgp(retains_with_blank_s, 1,
               strings_equal(variant, "ifonly") ? "Q" : NULL, "/ 0/64 0");
  char *gcg = get_formatted_string("#lexicon CSW21\n#cgp %s\n#game-type %s\n"
                                   "#player1 a A\n#player2 b B\n%s",
                                   cgp, variant, lines);
  assert(test_parse_gcg_string(gcg, config, config_get_game_history(config)) ==
         expected);
  free(gcg);
  free(cgp);
}

static void assert_after_gcg(Config *config, const char *lines, int num_events,
                             const char *racks_and_scores,
                             const char *known_rack) {
  assert_gcg_status(config, "ifonly", lines, ERROR_STATUS_SUCCESS);
  char *command = get_formatted_string("goto %d", num_events);
  load_and_exec_config_or_die(config, command);
  free(command);
  const Game *game = config_get_game(config);
  char *cgp = game_get_cgp(game, false);
  const char *actual = strchr(cgp, ' ') + 1;
  assert_strings_equal(actual, racks_and_scores);
  free(cgp);
  assert_rack_equals_string(
      game_get_ld(game),
      player_get_known_rack_from_phonies(game_get_player(game, 0)), known_rack);
  assert_same_as_reloaded(game);
}

static void test_gcg_lines(void) {
  Config *config = config_create_or_die(IF_ONLY_SETTINGS);
  // The tile taken is known from then on, and shown on the rack.
  assert_after_gcg(config, ">a: ABCDEFS @J8 - +0 0\n", 1, "Q/ 0/64 1", "Q");
  assert_on_board(config_get_game(config), 7, 9, "S", NULL);
  assert_after_gcg(config, ">a: ABCDEFS @J8 pass +0 0\n", 1, "Q/ 0/64 1", "Q");
  // What is left after an exchange is not.
  assert_after_gcg(config, ">a: ABCDEFS @J8 -AQ +0 0\n", 1, "/ 0/64 1", "");
  assert_after_gcg(config, ">a: ABCDEFS @J8 ex AQ +0 0\n", 1, "/ 0/64 1", "");
  // The Q is known until it is played.
  assert_after_gcg(config,
                   ">a: ABCDEFS @J8 - +0 0\n>b: AEINORT - +0 64\n"
                   ">a: ABCDEFQ E6 FE.DBACk/Q +98 98\n",
                   3, "/ 98/64 0", "");
  // The tiles that a rack doesn't give include the one given for the swap.
  assert_after_gcg(config, ">a: AB_____ @J8 - +0 0\n", 1, "Q/ 0/64 1", "Q");
  assert_after_gcg(config, ">a: ABC____ @J8 E6 FE.DBACk/Q +98 98\n", 1,
                   "/ 98/64 0", "");
  assert_after_gcg(config, ">a: ABC____ @J8 -AQ +0 0\n", 1, "/ 0/64 1", "");

  // An exchange that is given by its number of tiles can follow a swap, whether
  // the record has all the rack, some of it or none.
  static const char *const unknown_exchanges[] = {
      ">a: ABCDEFS @J8 -3 +0 0\n", ">a: ABCDEFS @J8 ex 3 +0 0\n",
      ">a: AB_____ @J8 -3 +0 0\n", ">a: _______ @J8 -7 +0 0\n",
      ">a:  @J8 -3 +0 0\n",        ">a: @J8 ex 3 +0 0\n",
  };
  Config *other_config = config_create_or_die(IF_ONLY_SETTINGS);
  for (size_t idx = 0;
       idx < sizeof(unknown_exchanges) / sizeof(unknown_exchanges[0]); idx++) {
    assert_after_gcg(config, unknown_exchanges[idx], 1, "/ 0/64 1", "");
    assert_on_board(config_get_game(config), 7, 9, "S", NULL);
    assert_all_tiles_accounted_for(config_get_game(config));
    char *gcg = get_config_gcg(config);
    assert(has_substring(gcg, idx == 3 ? "@J8 -7" : "@J8 -3"));
    assert(test_parse_gcg_string(gcg, other_config,
                                 config_get_game_history(other_config)) ==
           ERROR_STATUS_SUCCESS);
    char *other_gcg = get_config_gcg(other_config);
    assert_strings_equal(gcg, other_gcg);
    free(other_gcg);
    free(gcg);
    load_and_exec_config_or_die(config, "previous");
    assert_on_board(config_get_game(config), 7, 9, "s", "Q");
  }
  config_destroy(other_config);
  static const char *const bad_unknown_exchanges[] = {
      ">a: ABCDEFG @J8 -3 +0 0\n",
      ">a: ABCDEFS @I8 -3 +0 0\n",
      ">a: ABCDEFS @J8 -8 +0 0\n",
      ">a: @I8 -3 +0 0\n",
  };
  for (size_t idx = 0;
       idx < sizeof(bad_unknown_exchanges) / sizeof(bad_unknown_exchanges[0]);
       idx++) {
    assert_gcg_status(config, "ifonly", bad_unknown_exchanges[idx],
                      ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR);
  }
  assert_gcg_status(config, "classic", ">a: ABCDEFS @J8 -3 +0 0\n",
                    ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR);

  assert_gcg_status(config, "ifonly", ">a: ABCDEFG @J8 - +0 0\n",
                    ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR);
  assert_gcg_status(config, "ifonly", ">a: ABCDEFS @I8 - +0 0\n",
                    ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR);
  assert_gcg_status(config, "ifonly", ">a: ABCDEFS @J8 -- -0 0\n",
                    ERROR_STATUS_GCG_PARSE_NO_MATCHING_TOKEN);
  assert_gcg_status(config, "ifonly", ">a: ABCDEFS @J8 +0 0\n",
                    ERROR_STATUS_GCG_PARSE_NO_MATCHING_TOKEN);
  assert_gcg_status(config, "classic", ">a: ABCDEFS @J8 - +0 0\n",
                    ERROR_STATUS_GCG_PARSE_MOVE_VALIDATION_ERROR);
  config_destroy(config);
}

static void test_commit_arguments(void) {
  Config *config = config_create_or_die(IF_ONLY_SETTINGS "-var ifonly");
  load_config_words(config, retains_with_blank_s, 1, "Q",
                    "AEKNOST/BDFGHIL 100/100 4");
  static const struct {
    const char *command;
    error_code_t expected;
  } errors[] = {
      {"commit @J8", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"commit @I8 pass", ERROR_STATUS_MOVE_VALIDATION_IF_ONLY_INVALID_SWAP},
      {"commit @J8 J8", ERROR_STATUS_MOVE_VALIDATION_MISSING_FIELDS},
      {"commit @J8 J8 .OAK AEINRST", ERROR_STATUS_COMMIT_EXTRANEOUS_ARG},
      {"commit ex AE HIJKLMN OP", ERROR_STATUS_COMMIT_EXTRANEOUS_ARG},
      {"commit J8 .OAK A B", ERROR_STATUS_COMMIT_EXTRANEOUS_ARG},
      {"commit @J8 J8 .OAK A B", ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_ARG},
  };
  char *before = game_get_cgp(config_get_game(config), false);
  for (size_t idx = 0; idx < sizeof(errors) / sizeof(errors[0]); idx++) {
    assert_config_exec_status(config, errors[idx].command,
                              errors[idx].expected);
    assert_game_matches_cgp(config_get_game(config), before, false);
  }
  free(before);

  // The API that commits a move as one string.
  ErrorStack *error_stack = error_stack_create();
  free(config_commit_move(config, "@J8 J8 .OAK", NULL, error_stack));
  assert(error_stack_is_empty(error_stack));
  assert_on_board(config_get_game(config), 10, 9, "K", NULL);

  // Two passes after four scoreless turns end the game, and a player who
  // swapped has the tile they took left.
  load_config_words(config, retains_with_blank_s, 1, "Q",
                    "AEKNOST/BDFGHIL 100/100 4");
  load_and_exec_config_or_die(config, "commit @J8 pass");
  load_and_exec_config_or_die(config, "rack BDFGHIL");
  load_and_exec_config_or_die(config, "commit pass");
  const Game *game = config_get_game(config);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(100 - 20));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(100 - 17));
  error_stack_destroy(error_stack);
  config_destroy(config);
}

// A play that starts with a swap and comes off as the sixth scoreless turn ends
// the game. The swap stands: its player loses the value of the Q they took.
static void test_challenge_ends_game(const char *settings) {
  Config *config = config_create_or_die(settings);
  Config *other_config = config_create_or_die(settings);
  load_config_words(config, retains_with_blank_s, 1, "Q",
                    "AEKNOST/BDFGHIL 100/100 3");
  load_and_exec_config_or_die(config, "commit pass");
  load_and_exec_config_or_die(config, "rack BDFGHIL");
  load_and_exec_config_or_die(config, "commit pass");
  load_and_exec_config_or_die(config, "rack AEKNOST");
  load_and_exec_config_or_die(config, "commit @J8 J8 .NKT");
  assert(!game_over(config_get_game(config)));
  load_and_exec_config_or_die(config, "challenge");
  const Game *game = config_get_game(config);
  assert(game_get_game_end_reason(game) == GAME_END_REASON_CONSECUTIVE_ZEROS);
  assert(player_get_score(game_get_player(game, 0)) == int_to_equity(100 - 20));
  assert(player_get_score(game_get_player(game, 1)) == int_to_equity(100 - 17));
  assert_on_board(game, 7, 9, "S", NULL);
  assert(board_get_letter(game_get_board(game), 8, 9) ==
         ALPHABET_EMPTY_SQUARE_MARKER);

  char *gcg = get_config_gcg(config);
  assert(has_substring(gcg, ": AEKNOQT (AEKNOQT) -20 80"));
  assert(test_parse_gcg_string(gcg, other_config,
                               config_get_game_history(other_config)) ==
         ERROR_STATUS_SUCCESS);
  char *other_gcg = get_config_gcg(other_config);
  assert_strings_equal(gcg, other_gcg);
  free(other_gcg);
  free(gcg);
  load_and_exec_config_or_die(other_config, "goto end");
  for (int event_idx =
           game_history_get_num_events(config_get_game_history(config));
       event_idx > 0; event_idx--) {
    assert_games_are_equal(config_get_game(config),
                           config_get_game(other_config), true);
    load_and_exec_config_or_die(config, "previous");
    load_and_exec_config_or_die(other_config, "previous");
  }
  config_destroy(other_config);
  config_destroy(config);
}

// The rack that a player was penalized for at the end of the config's game, or
// NULL if the game has no penalties.
static const Rack *get_penalty_rack(const Config *config, int player_index) {
  const GameHistory *game_history = config_get_game_history(config);
  for (int event_idx = 0; event_idx < game_history_get_num_events(game_history);
       event_idx++) {
    const GameEvent *event = game_history_get_event(game_history, event_idx);
    if (game_event_get_type(event) == GAME_EVENT_END_RACK_PENALTY &&
        game_event_get_player_index(event) == player_index) {
      return game_event_get_const_rack(event);
    }
  }
  return NULL;
}

// A swap changes its player's rack. When the record has only some tiles of the
// rack that the swap was made from, an older rack is no longer the player's.
static void test_end_with_unknown_rack_after_swap(const char *settings) {
  Config *config = config_create_or_die(settings);
  // The E taken is also on the older rack, which has all the tiles known after
  // the swap.
  load_config_words(config, retains_with_blank_s, 1, "E",
                    "AEKNOST/BDFGHIL 100/100 3");
  load_and_exec_config_or_die(config, "commit pass");
  load_and_exec_config_or_die(config, "rack BDFGHIL");
  load_and_exec_config_or_die(config, "commit pass");
  load_and_exec_config_or_die(config, "rack KNST");
  load_and_exec_config_or_die(config, "commit @J8 J8 .NKT");
  assert_config_exec_status(config, "challenge",
                            ERROR_STATUS_COMMIT_PREVIOUS_PASS_NOT_FOUND);
  // The play stays, until its player's rack is given.
  assert(board_get_letter(game_get_board(config_get_game(config)), 8, 9) ==
         get_tile(config_get_game(config), "N"));
  load_and_exec_config_or_die(config, "previous");
  load_and_exec_config_or_die(config, "rack AEKNOST");
  load_and_exec_config_or_die(config, "commit @J8 J8 .NKT");
  load_and_exec_config_or_die(config, "challenge");
  const LetterDistribution *ld = config_get_ld(config);
  assert_rack_equals_string(ld, get_penalty_rack(config, 0), "AEEKNOT");
  assert_rack_equals_string(ld, get_penalty_rack(config, 1), "BDFGHIL");

  // When a pass ends the game, the tiles that are known stand for the rack, and
  // not those of the pass before the swap.
  load_config_words(config, retains_with_blank_s, 1, "Q",
                    "AEKNOST/BDFGHIL 100/100 2");
  load_and_exec_config_or_die(config, "commit pass");
  load_and_exec_config_or_die(config, "rack BDFGHIL");
  load_and_exec_config_or_die(config, "commit pass");
  load_and_exec_config_or_die(config, "rack KNST");
  load_and_exec_config_or_die(config, "commit @J8 J8 .NKT");
  load_and_exec_config_or_die(config, "challenge");
  load_and_exec_config_or_die(config, "rack BDFGHIL");
  load_and_exec_config_or_die(config, "commit pass");
  const Rack *penalty_rack = get_penalty_rack(config, 0);
  assert(penalty_rack != NULL);
  static const char *const known_tiles[] = {"K", "N", "Q", "T"};
  for (int tile_idx = 0; tile_idx < 4; tile_idx++) {
    assert(rack_get_letter(penalty_rack,
                           ld_hl_to_ml(ld, known_tiles[tile_idx])) > 0);
  }
  config_destroy(config);
}

// The record gives part of the rack that a phony with a tile upside down came
// from. That tile is known as itself, and the older rack has it.
static void test_end_with_unknown_rack_after_flip(const char *settings) {
  Config *config = config_create_or_die(settings);
  load_config_words(config, retains_with_blank_s, 1, "Q",
                    "AEKNOST/BDFGHIL 100/100 3");
  load_and_exec_config_or_die(config, "commit pass");
  load_and_exec_config_or_die(config, "rack BDFGHIL");
  load_and_exec_config_or_die(config, "commit pass");
  load_and_exec_config_or_die(config, "rack KN");
  load_and_exec_config_or_die(config, "commit J8 .Nz/K");
  load_and_exec_config_or_die(config, "challenge");
  const LetterDistribution *ld = config_get_ld(config);
  assert_rack_equals_string(ld, get_penalty_rack(config, 0), "AEKNOST");
  assert_rack_equals_string(ld, get_penalty_rack(config, 1), "BDFGHIL");
  config_destroy(config);
}

// The rack that a record gives all but the swapped tile of is known after the
// swap.
static void test_end_with_unknown_swapped_tile(void) {
  Config *config = config_create_or_die(IF_ONLY_SETTINGS);
  assert_gcg_status(config, "ifonly",
                    ">a: ABCDEFG - +0 0\n>b: GHILMO_ - +0 64\n"
                    ">a: ABCDEFG - +0 0\n>b: GHILMO_ - +0 64\n"
                    ">a: ABCDEFG - +0 0\n>b: GHILMO_ @J8 J8 .HLG +8 72\n"
                    ">b: GHILMO_ -- -8 64\n",
                    ERROR_STATUS_SUCCESS);
  load_and_exec_config_or_die(config, "goto end");
  const LetterDistribution *ld = config_get_ld(config);
  assert_rack_equals_string(ld, get_penalty_rack(config, 0), "ABCDEFG");
  assert_rack_equals_string(ld, get_penalty_rack(config, 1), "GHILMOQ");
  config_destroy(config);
}

enum {
  IF_ONLY_FILLER_ROWS = 6,
  IF_ONLY_FILLER_COLS = 15,
};

// Loads a position with an empty bag: O to play and an opponent with E and S,
// RETAINs with a Q under the s, and every other tile in rows at the top that no
// play touches.
static void load_empty_bag_position(Config *config, const char *racks) {
  const LetterDistribution *ld = config_get_ld(config);
  char filler[IF_ONLY_FILLER_ROWS][IF_ONLY_FILLER_COLS + 1];
  int num_tiles = 0;
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    int left = ld_get_dist(ld, ml);
    if (ml != BLANK_MACHINE_LETTER) {
      char *letter = ld_ml_to_hl(ld, (MachineLetter)ml);
      for (const char *used = "RETAINQOES"; *used != '\0'; used++) {
        left -= *used == letter[0] ? 1 : 0;
      }
      free(letter);
    }
    for (int tile_idx = 0; tile_idx < left; tile_idx++) {
      filler[num_tiles / IF_ONLY_FILLER_COLS][num_tiles % IF_ONLY_FILLER_COLS] =
          (char)(ml == BLANK_MACHINE_LETTER ? 'v' : 'A' + ml - 1);
      num_tiles++;
    }
  }
  assert(num_tiles == IF_ONLY_FILLER_ROWS * IF_ONLY_FILLER_COLS);
  BoardWord words[IF_ONLY_FILLER_ROWS + 1];
  for (int row = 0; row < IF_ONLY_FILLER_ROWS; row++) {
    filler[row][IF_ONLY_FILLER_COLS] = '\0';
    words[row] = (BoardWord){row, 0, filler[row]};
  }
  words[IF_ONLY_FILLER_ROWS] = retains_with_blank_s[0];
  char *rest = get_formatted_string("%s 0/0 0", racks);
  load_config_words(config, words, IF_ONLY_FILLER_ROWS + 1, "??Q", rest);
  free(rest);
  assert(bag_is_empty(game_get_bag(config_get_game(config))));
}

static void test_empty_bag(void) {
  Config *config = config_create_or_die(IF_ONLY_SETTINGS "-var ifonly");
  load_empty_bag_position(config, "O/ES");
  assert_config_exec_status(config, "endgame",
                            ERROR_STATUS_ENDGAME_UNSUPPORTED_VARIANT);
  // A player set to solve the endgame plays by equity.
  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_PEG,
      .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
      .fixed_seconds_per_move = 1.0,
      .num_threads = 1,
      .seed = 42,
  };
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  Move move;
  ErrorStack *error_stack = error_stack_create();
  play_chooser_choose_move(play_chooser, config_get_game(config), &move,
                           error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(move_get_type(&move) == GAME_EVENT_TILE_PLACEMENT_MOVE);
  error_stack_destroy(error_stack);
  play_chooser_destroy(play_chooser);

  // After the last play, its opponent can only accept or challenge it.
  load_and_exec_config_or_die(config, "commit J8 .O");
  load_and_exec_config_or_die(config, "addmoves @J8 pass");
  static const char *const swaps[] = {"commit @J8 pass", "commit 1",
                                      "cnote @J8 pass with a note",
                                      "commit @J8 9I E."};
  for (size_t idx = 0; idx < sizeof(swaps) / sizeof(swaps[0]); idx++) {
    assert_config_exec_status(
        config, swaps[idx],
        ERROR_STATUS_COMMIT_WAITING_FOR_PASS_OR_CHALLENGE_BONUS);
  }
  load_and_exec_config_or_die(config, "commit pass");
  assert(game_get_game_end_reason(config_get_game(config)) ==
         GAME_END_REASON_STANDARD);

  // A swap can come before the play that goes out: S is given, and the Q left
  // under the s would be too many to go out.
  load_empty_bag_position(config, "ES/O");
  load_and_exec_config_or_die(config, "commit @J8 J8 .E");
  const Game *game = config_get_game(config);
  assert(!game_over(game));
  assert_player(game, 0, "Q",
                equity_to_int(player_get_score(game_get_player(game, 0))));
  config_destroy(config);
}

// A player who weighs a challenge knows that a swap made before the phony
// stands: when the challenge ends the game, the other player loses the value of
// the tile taken and not of the one given.
static void test_challenge_value_after_swap(void) {
  Config *config = config_create_or_die(IF_ONLY_SETTINGS "-var ifonly");
  load_empty_bag_position(config, "ES/O");
  Game *game = game_duplicate(config_get_game(config));
  game_set_consecutive_scoreless_turns(game, MAX_SCORELESS_TURNS - 1);
  ValidatedMoves *vms = load_move(game, "@J8 J8 .E", true);
  assert(validated_moves_is_phony(vms, 0));
  // Static values are final spreads, in points.
  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .enable_challenges = true,
      .challenge_decision_seconds = 1.0,
      .num_threads = 1,
      .seed = 42,
  };
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  ChallengeDecision decision;
  ErrorStack *error_stack = error_stack_create();
  play_chooser_decide_challenge(play_chooser, game,
                                validated_moves_get_move(vms, 0), &decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(decision.move_is_phony);
  // Q and E less O.
  assert(within_epsilon(decision.challenge_value, 10 + 1 - 1));
  error_stack_destroy(error_stack);
  play_chooser_destroy(play_chooser);
  validated_moves_destroy(vms);
  game_destroy(game);
  config_destroy(config);
}

// With tiles in the bag, the challenger knows the tile that the swap took and
// those of the phony, and the rest of the rack could be any that are unseen.
static void test_challenge_value_after_swap_with_bag(void) {
  Config *config = config_create_or_die(IF_ONLY_SETTINGS "-var ifonly");
  load_config_words(config, retains_with_blank_s, 1, "Q",
                    "ABCDEFS/GHILMOP 0/64 0");
  Game *game = game_duplicate(config_get_game(config));
  game_set_consecutive_scoreless_turns(game, MAX_SCORELESS_TURNS - 1);
  ValidatedMoves *vms = load_move(game, "@J8 J8 .E", true);
  assert(validated_moves_is_phony(vms, 0));
  const PlayChooserStrategy strategy = {
      .pre_endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .endgame_eval = PLAY_CHOOSER_EVAL_STATIC,
      .enable_challenges = true,
      .challenge_decision_seconds = 1.0,
      .num_threads = 1,
      .seed = 42,
  };
  PlayChooser *play_chooser = play_chooser_create(&strategy);
  ChallengeDecision decision;
  ErrorStack *error_stack = error_stack_create();
  play_chooser_decide_challenge(play_chooser, game,
                                validated_moves_get_move(vms, 0), &decision,
                                error_stack);
  assert(error_stack_is_empty(error_stack));
  assert(decision.move_is_phony);
  // The challenger can't see the bag and the rest of the rack, whose tiles are
  // those of both with the swap's S on the board in place of the Q.
  const LetterDistribution *ld = game_get_ld(game);
  const int known_score = 10 + 1; // Q and E
  int num_unseen = bag_get_letters(game_get_bag(game)) + RACK_SIZE;
  int unseen_score = equity_to_int(rack_get_score(
                         ld, player_get_rack(game_get_player(
                                 game, game_get_player_on_turn_index(game))))) +
                     10 - 1;
  for (int ml = 0; ml < ld_get_size(ld); ml++) {
    unseen_score += bag_get_letter(game_get_bag(game), ml) *
                    equity_to_int(ld_get_score(ld, ml));
  }
  num_unseen -= 2;
  unseen_score -= known_score;
  // GHILMOP's own tiles cost 15.
  const double mean_rack_score =
      known_score + (RACK_SIZE - 2) * (double)unseen_score / num_unseen;
  assert(within_epsilon(decision.challenge_value, 64 - 15 + mean_rack_score));
  error_stack_destroy(error_stack);
  play_chooser_destroy(play_chooser);
  validated_moves_destroy(vms);
  game_destroy(game);
  config_destroy(config);
}

// The command that asks for a decision on a play has it in one word.
static void test_challenge_command(void) {
  Config *config = config_create_or_die(IF_ONLY_SETTINGS "-var ifonly");
  load_config_words(config, retains_with_blank_s, 1, "Q", "ABCDEFS/ 0/64 0");
  static const struct {
    const char *move;
    bool is_phony;
  } moves[] = {
      {"@J8.E6.FE.DBACk/Q", false},
      {"@J8.E6.FEEDCABk/Q", true},
      // Short flips, of which the second is played through the new S.
      {"9C.bAD/C", true},
      {"@J8.J4.FAcE./B", true},
      {"@J8.pass", false},
      {"@J8.ex.AQ", false},
  };
  for (size_t idx = 0; idx < sizeof(moves) / sizeof(moves[0]); idx++) {
    char *command =
        get_formatted_string("decidechallenge %s 1", moves[idx].move);
    load_and_exec_config_or_die(config, command);
    free(command);
    bool should_challenge = false;
    assert(config_get_challenge_decision(config, &should_challenge) ==
           moves[idx].is_phony);
  }
  config_destroy(config);
}

static void test_refusals(void) {
  Config *config = config_create_or_die(IF_ONLY_SETTINGS "-var ifonly");
  load_config_words(config, retains_with_blank_s, 1, "Q", "AEIKOST/ 0/64 0");
  assert_config_exec_status(config, "peg",
                            ERROR_STATUS_PEG_UNSUPPORTED_VARIANT);
  assert_config_exec_status(config, "infer 2 QATS 10",
                            ERROR_STATUS_INFERENCE_UNSUPPORTED_VARIANT);
  config_destroy(config);
}

// Sims, which play their candidates and then plays of their own from copies of
// the game, must take candidates with flips and swaps, leave the inference out
// and the game as it was.
static void test_sim(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp false -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 2 -threads 1 -plies 3 -iterations 60 -minplayiterations 10 "
      "-scondition none -sr rr -var ifonly");
  load_config_words(config, retains_with_two_blanks, 1, "?Q",
                    "ABCDEFS/ 0/64 0");
  load_and_exec_config_or_die(config, "commit @J8 E6 FE.DBACk/Q");
  load_and_exec_config_or_die(config, "rack AIKNOTU");
  char *before = game_get_cgp(config_get_game(config), false);
  load_and_exec_config_or_die(config, "gen");
  load_and_exec_config_or_die(
      config, "addmoves @E13 J8 .OAk/U, @E13 ex QU, J8 .OAk/U, @E13 pass");
  // The first is a phony, for its flip. Its rollouts have it taken off, and the
  // swap stand.
  ValidatedMoves *vms =
      load_move(config_get_game(config), "@E13 J8 .OAk/U", true);
  assert(validated_moves_is_phony(vms, 0));
  const SimCandidateAdjustment adjustment = {
      .move = *validated_moves_get_move(vms, 0), .challenged_off = true};
  validated_moves_destroy(vms);
  config_set_sim_candidate_adjustments(config, &adjustment, 1);
  load_and_exec_config_or_die(config, "sim");
  assert_game_matches_cgp(config_get_game(config), before, false);
  const SimResults *sim_results = config_get_sim_results(config);
  assert(sim_results_get_number_of_plays(sim_results) == 6);
  // The play taken off is worth what the swap and a pass are.
  double equity_taken_off = 0.0;
  double equity_of_pass = 1.0;
  for (int play_idx = 0; play_idx < 6; play_idx++) {
    const SimmedPlay *simmed_play =
        sim_results_get_simmed_play(sim_results, play_idx);
    const Stat *equity = simmed_play_get_equity_stat(simmed_play);
    assert(stat_get_num_samples(equity) > 0);
    const Move *move = simmed_play_get_move(simmed_play);
    if (compare_moves_without_equity(move, &adjustment.move, true) == -1) {
      equity_taken_off = stat_get_mean(equity);
    } else if (move_get_type(move) == GAME_EVENT_PASS) {
      equity_of_pass = stat_get_mean(equity);
    }
  }
  assert(within_epsilon(equity_taken_off, equity_of_pass));
  free(before);
  load_and_exec_config_or_die(config, "autoplay games 4");
  config_destroy(config);
}

// An autoplay_move_observer_t that counts, in an int, the turns whose opponent
// has tiles that are known.
static void count_turns_with_known_tiles(void *data, int worker_index,
                                         const Game *game, const Move *move,
                                         const Rack *leave,
                                         uint64_t game_number,
                                         int pair_game_number,
                                         int turn_number) {
  (void)worker_index;
  (void)move;
  (void)leave;
  (void)game_number;
  (void)pair_game_number;
  (void)turn_number;
  const Player *opponent =
      game_get_player(game, 1 - game_get_player_on_turn_index(game));
  if (!rack_is_empty(player_get_known_rack_from_phonies(opponent))) {
    (*(int *)data)++;
  }
}

// Autoplay's sims know the tiles that the opponent took in swaps and still has,
// which the sims print as the opponent's rack.
static void test_autoplay_known_tiles(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 2 -threads 1 -plies 2 -scondition none -sr rr -seed 7 "
      "-minplayiterations 10 -var ifonly");
  char *command =
      get_formatted_string("set -iterations %d", IF_ONLY_AUTOPLAY_ITERATIONS);
  load_and_exec_config_or_die(config, command);
  free(command);
  ErrorStack *error_stack = error_stack_create();
  config_load_win_pcts(config, error_stack);
  assert(error_stack_is_empty(error_stack));
  AutoplayArgs args;
  GameArgs game_args;
  args.game_args = &game_args;
  config_fill_autoplay_args(config, &args, AUTOPLAY_TYPE_DEFAULT, "12", 0, NULL,
                            0);
  args.pat_gen_output_name = NULL;
  autoplay_results_set_options(config_get_autoplay_results(config), "games",
                               error_stack);
  assert(error_stack_is_empty(error_stack));
  args.p1_sim_args.print_interval = IF_ONLY_AUTOPLAY_PRINT_INTERVAL;
  args.p2_sim_args.print_interval = IF_ONLY_AUTOPLAY_PRINT_INTERVAL;
  int num_turns_with_known_tiles = 0;
  args.move_observer = count_turns_with_known_tiles;
  args.move_observer_data = &num_turns_with_known_tiles;
  char *path = test_platform_make_temporary_file("magpie_if_only_");
  FILE *stream = fopen_or_die(path, "w");
  io_set_stream_out(stream);
  autoplay(&args, config_get_autoplay_results(config), error_stack);
  io_reset_stream_out();
  fclose_or_die(stream);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);

  char *output = get_string_from_file_or_die(path);
  const char *label = "Opp Rack:";
  int num_printed = 0;
  int num_with_known_tiles = 0;
  for (const char *found = strstr(output, label); found != NULL;
       found = strstr(found, label)) {
    found += strlen(label);
    num_printed++;
    num_with_known_tiles += found[strspn(found, " ")] != '\n' ? 1 : 0;
  }
  assert(num_turns_with_known_tiles > 0);
  assert(num_with_known_tiles >= num_turns_with_known_tiles);
  assert(num_with_known_tiles < num_printed);
  free(output);
  (void)remove(path);
  free(path);
  config_destroy(config);
}

// Analysis of an If Only record takes its variant from the record, and leaves
// out the inference that its sims are set to make.
static void test_analyze_record(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "
      "-numplays 3 -threads 1 -plies 2 -iterations 60 -minplayiterations 10 "
      "-sinfer true -var classic");
  char *directory = test_platform_make_temporary_directory("magpie_if_only_");
  char *gcg_path = get_formatted_string("%s/game.gcg", directory);
  ErrorStack *error_stack = error_stack_create();
  write_string_to_file(gcg_path, "w",
                       "#character-encoding UTF-8\n"
                       "#lexicon CSW21\n"
                       "#game-type ifonly\n"
                       "#player1 a a\n"
                       "#player2 b b\n"
                       ">a: AENQRST 8D RETAiNS/Q +64 64\n"
                       ">b: BDIIOTU @H8 - +0 0\n"
                       ">a: ABCDEFS E6 FE.DBACk/S +80 144\n"
                       ">b: BDIOQTU J8 .UQ +32 32\n",
                       error_stack);
  assert(error_stack_is_empty(error_stack));
  char *command = get_formatted_string("analyze %s", gcg_path);
  assert_config_exec_status(config, command, ERROR_STATUS_SUCCESS);
  free(command);
  error_stack_destroy(error_stack);
  test_platform_remove_directory_tree(directory);
  free(gcg_path);
  free(directory);
  config_destroy(config);
}

void test_if_only(void) {
  test_variants();
  Config *config = config_create_or_die(IF_ONLY_SETTINGS "-var ifonly");
  Game *game = config_game_create(config);
  test_flip_notation(game);
  test_flip_makes_phony(game);
  test_cgp(game);
  test_swap(game);
  test_scoreless_swaps(game);
  test_swap_cross_scores(game);
  test_unplay(game);
  test_challenge_off(game);
  test_move_identity(game);
  test_known_tiles(game);
  game_destroy(game);
  test_exactly_enough_for_flip(config);
  config_destroy(config);
  test_other_variants_have_none();
  test_generation(IF_ONLY_SETTINGS "-var ifonly",
                  IF_ONLY_SETTINGS "-var classic");
  test_generation(IF_ONLY_WMP_SETTINGS "-var ifonly",
                  IF_ONLY_WMP_SETTINGS "-var classic");
  test_generation(IF_ONLY_WMP_SETTINGS
                  "-var ifonly -pat CSW21 -pegadjust auto -poolshift 1",
                  NULL);
  test_pat_board_cache();
  test_generation(LONIFY_WMP_SETTINGS " -pegadjust auto -poolshift 1", NULL);
  test_generation(LONIFY_WMP_SETTINGS, IF_ONLY_WMP_SETTINGS "-var wordsmog");
  test_games(IF_ONLY_SETTINGS "-var ifonly", IF_ONLY_TEST_GAMES,
             MAX_GAME_EVENTS);
  test_lonify(LONIFY_WMP_SETTINGS);
  test_lonify(LONIFY_ALPHA_SETTINGS);
  test_games(LONIFY_WMP_SETTINGS, IF_ONLY_TEST_GAMES, MAX_GAME_EVENTS);
  test_commands_and_gcg();
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM == DEFAULT_BOARD_DIM) {
    // Which have this board's scores and tiles.
    test_gcg_lines();
    test_commit_arguments();
    test_challenge_ends_game(IF_ONLY_SETTINGS "-var ifonly");
    test_challenge_ends_game(LONIFY_ALPHA_SETTINGS);
    test_end_with_unknown_rack_after_swap(IF_ONLY_SETTINGS "-var ifonly");
    test_end_with_unknown_rack_after_swap(LONIFY_ALPHA_SETTINGS);
    test_end_with_unknown_rack_after_flip(IF_ONLY_SETTINGS "-var ifonly");
    test_end_with_unknown_swapped_tile();
    test_empty_bag();
    test_challenge_value_after_swap();
    test_challenge_value_after_swap_with_bag();
    // Slowly, without a wordmap.
    test_games(LONIFY_ALPHA_SETTINGS, 1, 8);
    test_alphagram_flips();
    test_opening_flips();
  }
  test_best_arrangement_scoring();
  test_challenge_command();
  test_refusals();
  test_sim();
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM == DEFAULT_BOARD_DIM) {
    // Whose games have such turns.
    test_autoplay_known_tiles();
    test_analyze_record();
  }
}

#else

void test_if_only(void) {}

#endif // MAGPIE_BIG
