#include "if_only_test.h"

#include "../src/def/board_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/rack_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/game_history.h"
#include "../src/ent/if_only_board.h"
#include "../src/ent/if_only_move.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/opening_move.h"
#include "../src/ent/pat_features.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/ent/sim_args.h"
#include "../src/ent/sim_results.h"
#include "../src/ent/stats.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/words.h"
#include "../src/impl/analyze.h"
#include "../src/impl/census_play_scores.h"
#include "../src/impl/cgp.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/gcg.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/play_chooser.h"
#include "../src/str/move_string.h"
#include "../src/str/validated_moves_string.h"
#include "../src/util/io_util.h"
#include "../src/util/string_util.h"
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
  // A game takes much longer on the larger board.
  // NOLINTNEXTLINE(misc-redundant-expression)
  IF_ONLY_TEST_GAMES = BOARD_DIM == DEFAULT_BOARD_DIM ? 3 : 1,
};

// Lonify's words come from a wordmap, or from a lexicon of alphagrams.
#define LONIFY_WMP_SETTINGS                                                    \
  "set -lex CSW21 -wmp true -s1 equity -s2 equity -r1 all -r2 all "            \
  "-numplays 1 -threads 1 -var lonify"
#define LONIFY_ALPHA_SETTINGS                                                  \
  "set -lex CSW21_alpha -wmp false -s1 equity -s2 equity -r1 all -r2 all "     \
  "-numplays 1 -threads 1 -var lonify"
#define IF_ONLY_SETTINGS                                                       \
  "set -lex CSW21 -wmp false -s1 equity -s2 equity -r1 all -r2 all "           \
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
  static const char *const moves[] = {
      "J8 .OAk/I",     "J8 .OAk/E",     "J8 .OaK/E",
      "@J8 J8 .OAk/I", "@H8 J8 .OAk/E", "@J8 J8 .OAk/E",
      "pass",          "@J8 pass",      "@H8 pass",
  };
  enum { NUM_MOVES = sizeof(moves) / sizeof(moves[0]) };
  ValidatedMoves *vms[NUM_MOVES];
  for (int idx = 0; idx < NUM_MOVES; idx++) {
    vms[idx] = load_move(game, moves[idx], true);
  }
  const Rack *rack = player_get_rack(game_get_player(game, 0));
  for (int first = 0; first < NUM_MOVES; first++) {
    for (int second = 0; second < NUM_MOVES; second++) {
      const Move *move = validated_moves_get_move(vms[first], 0);
      const Move *other = validated_moves_get_move(vms[second], 0);
      const int order = compare_moves_without_equity(move, other, true);
      const int reverse = compare_moves_without_equity(other, move, true);
      if (first == second) {
        assert(order == -1);
        continue;
      }
      // Two moves always have one order.
      assert(order != -1 && reverse == 1 - order);
      const IfOnlyMove if_only = move_get_if_only(move);
      const IfOnlyMove other_if_only = move_get_if_only(other);
      if (if_only.swap_taken_tile != other_if_only.swap_taken_tile) {
        assert(move_get_similarity_key(move, rack) !=
               move_get_similarity_key(other, rack));
      }
    }
  }
  for (int idx = 0; idx < NUM_MOVES; idx++) {
    validated_moves_destroy(vms[idx]);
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

// Every play MAGPIE generates must be a legal one of the game, written as it
// is read, and have no flip or swap.
static void test_generation(const char *settings) {
  Config *config = config_create_or_die(settings);
  Game *game = config_game_create(config);
  MoveList *move_list = move_list_create(IF_ONLY_TEST_PLAYS);
  MoveList *best_list = move_list_create(1);
  int num_blank_plays = 0;
  for (int game_idx = 0; game_idx < IF_ONLY_TEST_GAMES; game_idx++) {
    game_reset(game);
    game_seed(game, 100 + (uint64_t)game_idx);
    draw_starting_racks(game);
    while (!game_over(game)) {
      const MoveGenArgs args = {.game = game,
                                .move_list = move_list,
                                .eq_margin_movegen = 0,
                                .target_equity = EQUITY_MAX_VALUE};
      move_list_reset(move_list);
      generate_moves_for_game_override_record_type(&args, MOVE_RECORD_ALL);
      const int num_moves = move_list_get_count(move_list);
      for (int move_idx = 0; move_idx < num_moves; move_idx++) {
        const Move *move = move_list_get_move(move_list, move_idx);
        const IfOnlyMove if_only = move_get_if_only(move);
        assert(!if_only_move_has_flip(if_only) &&
               !if_only_move_has_swap(if_only));
        StringBuilder *sb = string_builder_create();
        string_builder_add_ucgi_move(sb, move, game_get_board(game),
                                     game_get_ld(game));
        if (strchr(string_builder_peek(sb), '/') != NULL) {
          num_blank_plays++;
        }
        ValidatedMoves *vms = load_move(game, string_builder_peek(sb), false);
        assert(compare_moves_without_equity(
                   move, validated_moves_get_move(vms, 0), true) == -1);
        validated_moves_destroy(vms);
        string_builder_destroy(sb);
      }
      move_list_reset(best_list);
      play_move(get_top_equity_move(game, best_list), game, NULL);
      assert_all_tiles_accounted_for(game);
    }
  }
  assert(num_blank_plays > 0);
  move_list_destroy(best_list);
  move_list_destroy(move_list);
  game_destroy(game);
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

typedef struct BestTurn {
  // As it is typed, and owned by whoever has the turn.
  char *move_string;
  int score;
  bool has_flip;
  bool has_swap;
} BestTurn;

// Replaces best with the play that scores the most after swap_prefix is made in
// game, if it scores more, with flipped (0 for none) as the tile that it plays
// upside down.
static void improve_turn(const Game *game, const char *swap_prefix,
                         MachineLetter flipped, MoveList *move_list,
                         BestTurn *best) {
  Game *game_with_blank = game_duplicate(game);
  if (flipped != 0) {
    // Upside down, the tile is one more blank.
    Rack *rack = player_get_rack(
        game_get_player(game_with_blank, game_get_player_on_turn_index(game)));
    rack_take_letter(rack, flipped);
    rack_add_letter(rack, BLANK_MACHINE_LETTER);
  }
  const MoveGenArgs args = {.game = game_with_blank,
                            .move_list = move_list,
                            .move_record_type = MOVE_RECORD_BEST,
                            .move_sort_type = MOVE_SORT_SCORE,
                            .eq_margin_movegen = 0,
                            .target_equity = EQUITY_MAX_VALUE};
  move_list_reset(move_list);
  generate_moves(&args);
  const Move *move = move_list_get_move(move_list, 0);
  const int score = equity_to_int(move_get_score(move));
  StringBuilder *sb = string_builder_create();
  string_builder_add_string(sb, swap_prefix);
  string_builder_add_ucgi_move(sb, move, game_get_board(game),
                               game_get_ld(game));
  char *move_string = string_builder_dump_and_destroy(sb, NULL);
  char *last_blank = strrchr(move_string, '?');
  const bool plays_flip = flipped != 0 && last_blank != NULL && score >= 50;
  if (score > best->score && (flipped == 0 || plays_flip)) {
    if (plays_flip) {
      char *letter = ld_ml_to_hl(game_get_ld(game), flipped);
      *last_blank = letter[0];
      free(letter);
    }
    free(best->move_string);
    *best = (BestTurn){.move_string = move_string,
                       .score = score,
                       .has_flip = plays_flip,
                       .has_swap = swap_prefix[0] != '\0'};
  } else {
    free(move_string);
  }
  game_destroy(game_with_blank);
}

// The turn of the most points: MAGPIE's own plays after each swap that the rack
// allows, or none, and with each of its tiles as one more blank. The caller
// frees its string.
static BestTurn get_best_turn(const Game *game, MoveList *move_list) {
  BestTurn best = {.move_string = string_duplicate("pass"), .score = 0};
  const int on_turn = game_get_player_on_turn_index(game);
  const Board *board = game_get_board(game);
  for (int square = -1; square < BOARD_DIM * BOARD_DIM; square++) {
    const int row = square / BOARD_DIM;
    const int col = square % BOARD_DIM;
    char *swap_prefix = NULL;
    Game *game_after_swap = NULL;
    if (square < 0) {
      swap_prefix = empty_string();
      game_after_swap = game_duplicate(game);
    } else if (board_get_tile_under_fake_blank(board, row, col) != 0 &&
               rack_get_letter(player_get_rack(game_get_player(game, on_turn)),
                               get_unblanked_machine_letter(
                                   board_get_letter(board, row, col))) > 0) {
      swap_prefix = get_formatted_string("@%c%d ", 'A' + col, row + 1);
      char *swap_and_pass = get_formatted_string("%spass", swap_prefix);
      ValidatedMoves *vms = load_move(game, swap_and_pass, false);
      free(swap_and_pass);
      game_after_swap = game_duplicate(game);
      play_move_without_drawing_tiles(validated_moves_get_move(vms, 0),
                                      game_after_swap);
      validated_moves_destroy(vms);
      game_set_player_on_turn_index(game_after_swap, on_turn);
      game_set_game_end_reason(game_after_swap, GAME_END_REASON_NONE);
    } else {
      continue;
    }
    const Rack *rack =
        player_get_rack(game_get_player(game_after_swap, on_turn));
    for (int ml = 0; ml < ld_get_size(game_get_ld(game)); ml++) {
      // 0 is for no flip, and a real blank can't be one. With two of those, a
      // third blank takes too long.
      if (ml == 0 || (rack_get_letter(rack, (MachineLetter)ml) > 0 &&
                      rack_get_letter(rack, BLANK_MACHINE_LETTER) < 2)) {
        improve_turn(game_after_swap, swap_prefix, (MachineLetter)ml, move_list,
                     &best);
      }
    }
    game_destroy(game_after_swap);
    free(swap_prefix);
  }
  return best;
}

// Games of the best turns, up to max_turns, entered with commands: each turn
// must score what the search for it found and leave a game that is the same as
// one loaded from its CGP, and the GCG must have the same games.
static void test_games(const char *settings, int num_games, int max_turns) {
  Config *config = config_create_or_die(settings);
  Config *other_config = config_create_or_die(settings);
  MoveList *move_list = move_list_create(1);
  int num_flips = 0;
  int num_swaps = 0;
  int num_swaps_with_flips = 0;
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
      const BestTurn turn = get_best_turn(game, move_list);
      num_flips += turn.has_flip ? 1 : 0;
      num_swaps += turn.has_swap ? 1 : 0;
      num_swaps_with_flips += turn.has_flip && turn.has_swap ? 1 : 0;
      ValidatedMoves *vms = load_move(game, turn.move_string, false);
      assert(move_get_score(validated_moves_get_move(vms, 0)) ==
             int_to_equity(turn.score));
      validated_moves_destroy(vms);
      char *command = get_formatted_string("commit %s", turn.move_string);
      load_and_exec_config_or_die(config, command);
      free(command);
      free(turn.move_string);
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
  assert(num_flips > num_games && num_swaps > 0);
  assert(num_swaps_with_flips > 0);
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
  game_destroy(game);
  test_exactly_enough_for_flip(config);
  config_destroy(config);
  test_other_variants_have_none();
  test_generation(IF_ONLY_SETTINGS "-var ifonly");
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
    test_empty_bag();
    // Slowly, without a wordmap.
    test_games(LONIFY_ALPHA_SETTINGS, 1, 8);
  }
  test_challenge_command();
  test_refusals();
  test_sim();
}

#else

void test_if_only(void) {}

#endif // MAGPIE_BIG
