#include "big_wordsmog_test.h"

#include "../src/compat/cfile.h"
#include "../src/def/bit_rack_defs.h"
#include "../src/def/board_defs.h"
#include "../src/def/cross_set_defs.h"
#include "../src/def/equity_defs.h"
#include "../src/def/game_defs.h"
#include "../src/def/game_history_defs.h"
#include "../src/def/kwg_defs.h"
#include "../src/def/letter_distribution_defs.h"
#include "../src/def/move_defs.h"
#include "../src/def/players_data_defs.h"
#include "../src/def/wmp_defs.h"
#include "../src/def/wordsmog_defs.h"
#include "../src/ent/bag.h"
#include "../src/ent/board.h"
#include "../src/ent/dictionary_word.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/kwg.h"
#include "../src/ent/kwg_alpha.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/pat.h"
#include "../src/ent/player.h"
#include "../src/ent/players_data.h"
#include "../src/ent/rack.h"
#include "../src/ent/validated_move.h"
#include "../src/ent/win_pct.h"
#include "../src/ent/wmp.h"
#include "../src/ent/words.h"
#include "../src/ent/wordsmog_words.h"
#include "../src/impl/autoplay_solvers.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/kwg_maker.h"
#include "../src/impl/move_gen.h"
#include "../src/impl/play_chooser.h"
#include "../src/impl/wordsmog_arrangement.h"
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

// WordSmog from a big build's wordmap, against the slow generator, which plays
// from a word graph of alphagrams: each word's letters in alphabetical order.

#ifdef MAGPIE_BIG

#define BIG_WORDSMOG_ENDGAME_CGP                                               \
  "5U4OHMIC/5N3WREATH/5T4FAX2/5i3B1VIA1/5N3L1E3/5G2VELDT2/5E3S5/"              \
  "5DREKS1F3/8YELL3/4ABASER1U3/4GYM3ZO3/WAITE5OR2J/10OI2A/3QUOIT1PINNER/"      \
  "4RENEGADE2P CDIOST?/AIINOOU 450/392 0"
#define BIG_WORDSMOG_PRE_ENDGAME_CGP                                           \
  "5U4OHMIC/5N3WREATH/5T4FAX2/5i3B1VIA1/5N3L1E3/5G2VELDT2/5E3S5/"              \
  "5DREKS1F3/8YELL3/4ABASER1U3/4GYM3ZO3/WAITE5OR2J/10OI2A/3QUOIT1PINNER/"      \
  "4RENEGADE3 CDIOST?/AIINOOU 450/392 0"
// TSREAIN is in no word of the classic game, so nothing extends it there.
#define BIG_WORDSMOG_CLASSIC_DEAD_END_CGP                                      \
  "15/15/15/15/15/15/15/1TSREAIN7/15/15/15/15/15/15/15 VBBAOAI/ 0/0 0"

enum {
  BIG_WORDSMOG_TEST_SEED = 20261026,
  ARRANGEMENT_TEST_CASES = 6000,
  // The most letters a case's tiles are of.
  ARRANGEMENT_TEST_MAX_POOL = 8,
  ARRANGEMENT_TEST_MAX_BLANKS = 4,
  ARRANGEMENT_TEST_MAX_SETS = 12,
  // The alpha generator lists every arrangement of a play's tiles. A position
  // with more plays than this is left out of the comparison of lists.
  LISTED_PLAYS_TEST_MAX_PLAYS = 60000,
};

// ----- arrangements ---------------------------------------------------------

static uint64_t random_next(uint64_t *state) {
  *state ^= *state << 13;
  *state ^= *state >> 7;
  *state ^= *state << 17;
  return *state;
}

static int random_below(uint64_t *state, int bound) {
  return (int)((random_next(state) >> 8) % (uint64_t)bound);
}

static void sort_letters(MachineLetter *letters, int num_letters) {
  for (int letter_idx = 1; letter_idx < num_letters; letter_idx++) {
    const MachineLetter ml = letters[letter_idx];
    int insert_idx = letter_idx;
    while (insert_idx > 0 && letters[insert_idx - 1] > ml) {
      letters[insert_idx] = letters[insert_idx - 1];
      insert_idx--;
    }
    letters[insert_idx] = ml;
  }
}

// Tries every tile on every square, and every letter for every blank.
typedef struct ArrangementSearch {
  const WordsmogSquare *squares;
  int num_squares;
  const WordsmogTiles *tiles;
  // Copies of the sets, each in ascending order, for two blanks or more.
  WordsmogBlankSet blank_sets[ARRANGEMENT_TEST_MAX_SETS];
  int num_blank_sets;
  MachineLetter pool[ARRANGEMENT_TEST_MAX_POOL];
  int pool_size;
  int counts_left[WORDSMOG_MAX_TILES];
  int blanks_left;
  MachineLetter current[WORDSMOG_MAX_TILES];
  bool found;
  Equity best_total;
  Equity best_score;
  MachineLetter best_tiles[WORDSMOG_MAX_TILES];
} ArrangementSearch;

static bool search_blanks_are_valid(const ArrangementSearch *search) {
  const int num_blanks = search->tiles->num_blanks;
  MachineLetter letters[WORDSMOG_MAX_TILES];
  int num_letters = 0;
  for (int square_idx = 0; square_idx < search->num_squares; square_idx++) {
    if (get_is_blanked(search->current[square_idx])) {
      letters[num_letters++] =
          get_unblanked_machine_letter(search->current[square_idx]);
    }
  }
  assert(num_letters == num_blanks);
  if (num_blanks == 0) {
    return true;
  }
  if (num_blanks == 1) {
    return ((search->tiles->blank_letters >> letters[0]) & 1U) != 0;
  }
  sort_letters(letters, num_letters);
  for (int set_idx = 0; set_idx < search->num_blank_sets; set_idx++) {
    if (memcmp(letters, search->blank_sets[set_idx].letters,
               (size_t)num_blanks * sizeof(MachineLetter)) == 0) {
      return true;
    }
  }
  return false;
}

static void search_consider(ArrangementSearch *search) {
  if (!search_blanks_are_valid(search)) {
    return;
  }
  const WordsmogTiles *tiles = search->tiles;
  Equity score = 0;
  Equity adjustment = 0;
  for (int square_idx = 0; square_idx < search->num_squares; square_idx++) {
    const WordsmogSquare *square = &search->squares[square_idx];
    const MachineLetter tile = search->current[square_idx];
    const MachineLetter ml = get_unblanked_machine_letter(tile);
    Equity tile_score = tiles->blank_score;
    for (int letter_idx = 0;
         letter_idx < tiles->num_letters && !get_is_blanked(tile);
         letter_idx++) {
      if (tiles->letters[letter_idx] == ml) {
        tile_score = tiles->scores[letter_idx];
      }
    }
    score += tile_score * square->coefficient;
    if (((tiles->vowels >> ml) & 1U) != 0) {
      adjustment += square->vowel_adjustment;
    }
  }
  const Equity total = score + adjustment;
  const size_t num_bytes = (size_t)search->num_squares * sizeof(MachineLetter);
  if (!search->found || total > search->best_total ||
      (total == search->best_total &&
       (score > search->best_score ||
        (score == search->best_score &&
         memcmp(search->current, search->best_tiles, num_bytes) < 0)))) {
    search->found = true;
    search->best_total = total;
    search->best_score = score;
    memcpy(search->best_tiles, search->current, num_bytes);
  }
}

static void search_from_square(ArrangementSearch *search, int square_idx) {
  if (square_idx == search->num_squares) {
    search_consider(search);
    return;
  }
  const uint64_t cross_set = search->squares[square_idx].cross_set;
  for (int letter_idx = 0; letter_idx < search->tiles->num_letters;
       letter_idx++) {
    const MachineLetter ml = search->tiles->letters[letter_idx];
    if (search->counts_left[letter_idx] > 0 && ((cross_set >> ml) & 1U) != 0) {
      search->counts_left[letter_idx]--;
      search->current[square_idx] = ml;
      search_from_square(search, square_idx + 1);
      search->counts_left[letter_idx]++;
    }
  }
  for (int pool_idx = 0; pool_idx < search->pool_size; pool_idx++) {
    const MachineLetter ml = search->pool[pool_idx];
    if (search->blanks_left > 0 && ((cross_set >> ml) & 1U) != 0) {
      search->blanks_left--;
      search->current[square_idx] = get_blanked_machine_letter(ml);
      search_from_square(search, square_idx + 1);
      search->blanks_left++;
    }
  }
}

// A random set of the pool's letters.
static uint64_t random_letters(uint64_t *random_state,
                               const MachineLetter *pool, int pool_size) {
  uint64_t letters = 0;
  for (int pool_idx = 0; pool_idx < pool_size; pool_idx++) {
    if (random_below(random_state, 2) == 0) {
      letters |= (uint64_t)1 << pool[pool_idx];
    }
  }
  return letters;
}

// Checks one random case. Returns whether it had a legal arrangement.
static bool check_arrangement_case(uint64_t *random_state, int num_squares,
                                   int num_blanks, bool all_different) {
  ArrangementSearch search;
  memset(&search, 0, sizeof(search));
  // Letters from the whole of what a BitRack holds.
  search.pool_size =
      all_different
          ? ARRANGEMENT_TEST_MAX_POOL
          : 2 + random_below(random_state, num_blanks > 2
                                               ? 3
                                               : ARRANGEMENT_TEST_MAX_POOL - 2);
  uint64_t pool_letters = 0;
  for (int pool_idx = 0; pool_idx < search.pool_size;) {
    const MachineLetter ml =
        (MachineLetter)(1 + random_below(random_state,
                                         BIT_RACK_MAX_ALPHABET_SIZE - 1));
    if (((pool_letters >> ml) & 1U) == 0) {
      pool_letters |= (uint64_t)1 << ml;
      search.pool[pool_idx++] = ml;
    }
  }
  sort_letters(search.pool, search.pool_size);

  const bool is_opening = random_below(random_state, 3) == 0;
  WordsmogSquare squares[WORDSMOG_MAX_TILES];
  for (int square_idx = 0; square_idx < num_squares; square_idx++) {
    squares[square_idx] = (WordsmogSquare){
        .cross_set =
            random_below(random_state, 3) == 0
                ? random_letters(random_state, search.pool, search.pool_size)
                : pool_letters,
        .coefficient = 1 + random_below(random_state, 9),
        .vowel_adjustment = is_opening && random_below(random_state, 2) == 0
                                ? -1000 * random_below(random_state, 4)
                                : 0,
    };
  }

  WordsmogTiles tiles;
  memset(&tiles, 0, sizeof(tiles));
  tiles.num_blanks = num_blanks;
  tiles.blank_score = random_below(random_state, 4) == 0 ? 1000 : 0;
  tiles.vowels = random_letters(random_state, search.pool, search.pool_size);
  int counts[ARRANGEMENT_TEST_MAX_POOL] = {0};
  for (int tile_idx = 0; tile_idx < num_squares - num_blanks; tile_idx++) {
    counts[all_different ? tile_idx
                         : random_below(random_state, search.pool_size)]++;
  }
  for (int pool_idx = 0; pool_idx < search.pool_size; pool_idx++) {
    if (counts[pool_idx] > 0) {
      tiles.letters[tiles.num_letters] = search.pool[pool_idx];
      tiles.counts[tiles.num_letters] = counts[pool_idx];
      tiles.scores[tiles.num_letters] = 1000 * random_below(random_state, 5);
      tiles.num_letters++;
    }
  }
  wordsmog_tiles_prepare(&tiles);
  WordsmogBlankSet blank_sets[ARRANGEMENT_TEST_MAX_SETS];
  if (num_blanks == 1) {
    tiles.blank_letters =
        random_letters(random_state, search.pool, search.pool_size);
  } else if (num_blanks > 1) {
    search.num_blank_sets =
        1 + random_below(random_state, ARRANGEMENT_TEST_MAX_SETS);
    for (int set_idx = 0; set_idx < search.num_blank_sets; set_idx++) {
      for (int blank_idx = 0; blank_idx < num_blanks; blank_idx++) {
        blank_sets[set_idx].letters[blank_idx] =
            search.pool[random_below(random_state, search.pool_size)];
      }
      search.blank_sets[set_idx] = blank_sets[set_idx];
      sort_letters(search.blank_sets[set_idx].letters, num_blanks);
    }
    wordsmog_tiles_set_blank_sets(&tiles, blank_sets, search.num_blank_sets);
  }

  search.squares = squares;
  search.num_squares = num_squares;
  search.tiles = &tiles;
  search.blanks_left = num_blanks;
  memcpy(search.counts_left, tiles.counts, sizeof(tiles.counts));
  search_from_square(&search, 0);

  // Twice, as the first may build the tiles' states and reorder their sets.
  for (int repeat = 0; repeat < 2; repeat++) {
    WordsmogArrangement arrangement;
    const bool found =
        wordsmog_best_arrangement(squares, num_squares, &tiles, &arrangement);
    assert(found == search.found);
    if (found) {
      assert(arrangement.score == search.best_score);
      assert(arrangement.score + arrangement.adjustment == search.best_total);
      assert(memcmp(arrangement.tiles, search.best_tiles,
                    (size_t)num_squares * sizeof(MachineLetter)) == 0);
      const Equity score_bound =
          wordsmog_score_bound(squares, num_squares, &tiles);
      const Equity cross_set_bound =
          wordsmog_cross_set_bound(squares, num_squares, &tiles, score_bound);
      assert(cross_set_bound <= score_bound);
      assert(arrangement.score <= cross_set_bound);
    }
  }
  return search.found;
}

static void test_arrangements(void) {
  uint64_t random_state = BIG_WORDSMOG_TEST_SEED;
  int num_legal[ARRANGEMENT_TEST_MAX_BLANKS + 1] = {0};
  for (int case_idx = 0; case_idx < ARRANGEMENT_TEST_CASES; case_idx++) {
    const int max_blanks = ARRANGEMENT_TEST_MAX_BLANKS;
    const int num_blanks = case_idx % (max_blanks + 1);
    // Three blanks and more on many squares take a while to search.
    const int max_squares =
        num_blanks > 2 && case_idx % 40 > max_blanks ? 5 : WORDSMOG_MAX_TILES;
    const int min_squares = num_blanks > 0 ? num_blanks : 1;
    const int num_squares =
        min_squares +
        random_below(&random_state, max_squares - min_squares + 1);
    num_legal[num_blanks] +=
        check_arrangement_case(&random_state, num_squares, num_blanks, false);
  }
  for (int num_blanks = 0; num_blanks <= ARRANGEMENT_TEST_MAX_BLANKS;
       num_blanks++) {
    assert(num_legal[num_blanks] >
           ARRANGEMENT_TEST_CASES / (ARRANGEMENT_TEST_MAX_BLANKS + 1) / 3);
  }
  // Every tile different, for the most multisets of them.
  for (int case_idx = 0; case_idx < 20; case_idx++) {
    check_arrangement_case(&random_state, WORDSMOG_MAX_TILES, case_idx % 3,
                           true);
  }
}

// ----- positions ------------------------------------------------------------

// A word graph of the alphagrams of kwg's words.
static KWG *create_alphagram_kwg(const KWG *kwg) {
  DictionaryWordList *words = dictionary_word_list_create();
  kwg_write_words(kwg, kwg_get_dawg_root_node_index(kwg), words, NULL);
  DictionaryWordList *alphagrams = dictionary_word_list_create();
  for (int word_idx = 0; word_idx < dictionary_word_list_get_count(words);
       word_idx++) {
    const DictionaryWord *word = dictionary_word_list_get_word(words, word_idx);
    const int length = dictionary_word_get_length(word);
    MachineLetter letters[BOARD_DIM];
    memcpy(letters, dictionary_word_get_word(word),
           (size_t)length * sizeof(MachineLetter));
    sort_letters(letters, length);
    dictionary_word_list_add_word(alphagrams, letters, length);
  }
  dictionary_word_list_sort(alphagrams);
  DictionaryWordList *unique_alphagrams = dictionary_word_list_create();
  dictionary_word_list_unique(alphagrams, unique_alphagrams);
  KWG *alphagram_kwg = make_kwg_from_words(
      unique_alphagrams, KWG_MAKER_OUTPUT_DAWG, KWG_MAKER_MERGE_EXACT);
  dictionary_word_list_destroy(unique_alphagrams);
  dictionary_word_list_destroy(alphagrams);
  dictionary_word_list_destroy(words);
  return alphagram_kwg;
}

// Adds the letters of the tiles from (row, col) on to rack.
static void add_tiles_beyond(const Board *board, int row, int col, int row_step,
                             int col_step, Rack *rack) {
  row += row_step;
  col += col_step;
  while (board_is_position_in_bounds(row, col) &&
         !board_is_empty(board, row, col)) {
    rack_add_letter(
        rack, get_unblanked_machine_letter(board_get_letter(board, row, col)));
    row += row_step;
    col += col_step;
  }
}

// Every empty square's cross sets hold the letters that make an alphagram with
// the tiles beside it.
static void assert_cross_sets_are_right(const Game *game,
                                        const KWG *alphagram_kwg) {
  const Board *board = game_get_board(game);
  const int ld_size = ld_get_size(game_get_ld(game));
  for (int square = 0; square < 2 * BOARD_DIM * BOARD_DIM; square++) {
    const int dir = square / (BOARD_DIM * BOARD_DIM);
    const int row = square / BOARD_DIM % BOARD_DIM;
    const int col = square % BOARD_DIM;
    if (!board_is_empty(board, row, col)) {
      continue;
    }
    Rack rack;
    rack_set_dist_size_and_reset(&rack, ld_size);
    const int row_step = board_is_dir_vertical(dir) ? 0 : 1;
    const int col_step = 1 - row_step;
    add_tiles_beyond(board, row, col, row_step, col_step, &rack);
    add_tiles_beyond(board, row, col, -row_step, -col_step, &rack);
    uint64_t expected = 0;
    if (rack_is_empty(&rack)) {
      expected = TRIVIAL_CROSS_SET;
    }
    for (int ml = 1; ml < ld_size && !rack_is_empty(&rack); ml++) {
      rack_add_letter(&rack, (MachineLetter)ml);
      if (kwg_accepts_alpha(alphagram_kwg, &rack)) {
        // The blank's bit is set if there are any.
        expected |= ((uint64_t)1 << ml) | 1U;
      }
      rack_take_letter(&rack, (MachineLetter)ml);
    }
    assert(board_get_cross_set(board, row, col, dir, 0) == expected);
  }
}

// The word graph of alphagrams gives the same cross sets as the wordmap beside
// each letter and each pair of letters.
static void assert_alphagram_cross_sets_match(const Game *game,
                                              const KWG *alphagram_kwg) {
  const LetterDistribution *ld = game_get_ld(game);
  const int ld_size = ld_get_size(ld);
  const WMP *wmp = player_get_wmp(game_get_player(game, 0));
  assert(wmp != NULL);
  uint64_t letters_found = 0;
  for (int ml = 1; ml < ld_size; ml++) {
    // 0 is for no other letter.
    for (int other_ml = 0; other_ml <= ml; other_ml++) {
      Rack rack;
      rack_set_dist_size_and_reset(&rack, ld_size);
      rack_add_letter(&rack, (MachineLetter)ml);
      if (other_ml > 0) {
        rack_add_letter(&rack, (MachineLetter)other_ml);
      }
      const uint64_t cross_set =
          kwg_compute_alpha_cross_set(alphagram_kwg, &rack);
      assert(cross_set == wordsmog_get_cross_set(wmp, NULL, ld, &rack));
      letters_found |= cross_set;
    }
  }
  // All of them, up to the last of Polish's 32.
  assert(letters_found == ((uint64_t)1 << ld_size) - 2);
}

// Generates plays from the wordmap, or with alphagram_kwg from it.
static void generate_plays(const Game *game, const KWG *alphagram_kwg,
                           move_record_t record_type, move_sort_t sort_type,
                           MoveList *plays) {
  const MoveGenArgs args = {
      .game = game,
      .move_list = plays,
      .move_record_type = record_type,
      .move_sort_type = sort_type,
      .override_kwg = alphagram_kwg,
      .eq_margin_movegen = 0,
      .target_equity = EQUITY_MAX_VALUE,
  };
  generate_moves(&args);
}

static void assert_best_plays_match(const Game *game, const KWG *alphagram_kwg,
                                    move_sort_t sort_type) {
  MoveList *wmp_plays = move_list_create(1);
  MoveList *alpha_plays = move_list_create(1);
  generate_plays(game, NULL, MOVE_RECORD_BEST, sort_type, wmp_plays);
  generate_plays(game, alphagram_kwg, MOVE_RECORD_BEST, sort_type, alpha_plays);
  const Move *wmp_play = move_list_get_move(wmp_plays, 0);
  const Move *alpha_play = move_list_get_move(alpha_plays, 0);
  // -1 is for plays that are the same.
  if (compare_moves(wmp_play, alpha_play, /*allow_duplicates=*/true) != -1) {
    print_game(game, wmp_plays);
    print_game(game, alpha_plays);
    log_fatal("the wordmap's best play differs from the alphagrams'");
  }
  move_list_destroy(alpha_plays);
  move_list_destroy(wmp_plays);
}

// The words that a play forms are all valid, and valid for a player to enter.
static void assert_play_is_valid(const Game *game, const Move *play) {
  if (move_get_type(play) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
    return;
  }
  const Player *player =
      game_get_player(game, game_get_player_on_turn_index(game));
  FormedWords *words = formed_words_create(game_get_board(game), play);
  formed_words_populate_player_validities(player, player_get_kwg(player), words,
                                          GAME_VARIANT_WORDSMOG);
  for (int word_idx = 0; word_idx < formed_words_get_num_words(words);
       word_idx++) {
    assert(formed_words_get_word_valid(words, word_idx));
  }
  formed_words_destroy(words);
}

// Gives the player on turn a random rack of num_tiles tiles, num_blanks of them
// blanks. Returns false if the tiles left can't make one.
static bool draw_test_rack(const Game *game, int num_tiles, int num_blanks) {
  const int player_idx = game_get_player_on_turn_index(game);
  return_rack_to_bag(game, player_idx);
  Bag *bag = game_get_bag(game);
  Rack *rack = player_get_rack(game_get_player(game, player_idx));
  const int blanks_in_bag = bag_get_letter(bag, BLANK_MACHINE_LETTER);
  if (blanks_in_bag < num_blanks ||
      bag_get_letters(bag) - blanks_in_bag < num_tiles - num_blanks) {
    return false;
  }
  for (int blank_idx = 0; blank_idx < num_blanks; blank_idx++) {
    bag_draw_letter(bag, BLANK_MACHINE_LETTER, player_idx);
    rack_add_letter(rack, BLANK_MACHINE_LETTER);
  }
  while (rack_get_total_letters(rack) < num_tiles) {
    const MachineLetter ml = bag_draw_random_letter(bag, player_idx);
    if (ml == BLANK_MACHINE_LETTER) {
      bag_add_letter(bag, ml, player_idx);
    } else {
      rack_add_letter(rack, ml);
    }
  }
  return true;
}

typedef struct BlankRack {
  int num_tiles;
  int num_blanks;
} BlankRack;

// Compares the best plays of a random rack of blank_rack's kind. Returns false
// if the tiles left can't make one.
static bool compare_blank_rack(const Game *game, const KWG *alphagram_kwg,
                               const BlankRack *blank_rack) {
  Game *blank_game = game_duplicate(game);
  const bool has_rack =
      draw_test_rack(blank_game, blank_rack->num_tiles, blank_rack->num_blanks);
  if (has_rack) {
    // By score, as by equity keeping the blanks beats playing them.
    assert_best_plays_match(blank_game, alphagram_kwg, MOVE_SORT_SCORE);
  }
  game_destroy(blank_game);
  return has_rack;
}

// Compares plays at each turn of num_games games, for the rack dealt and for
// each of the blank racks that the tiles left can make.
static void compare_positions(const char *settings, int num_games) {
  static const BlankRack blank_racks[] = {{1, 1}, {5, 1}, {2, 2}, {4, 2},
                                          {3, 3}, {4, 3}, {4, 4}};
  const int num_blank_racks =
      (int)(sizeof(blank_racks) / sizeof(blank_racks[0]));
  Config *config = config_create_or_die(settings);
  Game *game = config_game_create(config);
  KWG *alphagram_kwg =
      create_alphagram_kwg(player_get_kwg(game_get_player(game, 0)));
  assert_alphagram_cross_sets_match(game, alphagram_kwg);
  MoveList *best_play = move_list_create(1);
  int num_turns = 0;
  uint32_t compared_racks = 0;
  for (int game_idx = 0; game_idx < num_games; game_idx++) {
    game_reset(game);
    game_seed(game, (uint64_t)game_idx + 1);
    draw_starting_racks(game);
    while (!game_over(game)) {
      assert_cross_sets_are_right(game, alphagram_kwg);
      const Rack *rack = player_get_rack(
          game_get_player(game, game_get_player_on_turn_index(game)));
      if (rack_get_letter(rack, BLANK_MACHINE_LETTER) <= 1) {
        assert_best_plays_match(game, alphagram_kwg, MOVE_SORT_EQUITY);
      }
      for (int rack_idx = 0; rack_idx < num_blank_racks; rack_idx++) {
        if (compare_blank_rack(game, alphagram_kwg, &blank_racks[rack_idx])) {
          compared_racks |= 1U << rack_idx;
        }
      }
      const Move *play = get_top_equity_move(game, best_play);
      assert_play_is_valid(game, play);
      play_move(play, game, NULL);
      num_turns++;
    }
  }
  assert(num_turns > 8 * num_games);
  assert(compared_racks == (1U << num_blank_racks) - 1);
  move_list_destroy(best_play);
  kwg_destroy(alphagram_kwg);
  game_destroy(game);
  config_destroy(config);
}

static void test_positions(void) {
  // NOLINTNEXTLINE(misc-redundant-expression)
  const bool is_default_board = BOARD_DIM == DEFAULT_BOARD_DIM;
  const int num_games = is_default_board ? 2 : 1;
  // The larger board's tiles, on either board, for four blanks.
  compare_positions("set -lex CSW21 -ld english_super -wmp true -var wordsmog "
                    "-s1 equity -s2 equity",
                    num_games);
  compare_positions("set -lex OSPS49 -ld polish_super -wmp true -var wordsmog "
                    "-s1 equity -s2 equity",
                    num_games);
}

// ----- lists of plays -------------------------------------------------------

// A play's place and tiles, a blank as a blank of no letter, in ascending
// order: the plays that arrange the same tiles in the same place have the same
// key.
typedef struct PlayGroupKey {
  uint8_t row;
  uint8_t col;
  uint8_t dir;
  uint8_t length;
  MachineLetter tiles[WORDSMOG_MAX_TILES];
} PlayGroupKey;

typedef struct PlayRecord {
  PlayGroupKey key;
  const Move *play;
} PlayRecord;

static int compare_play_records(const void *left, const void *right) {
  const PlayRecord *left_record = (const PlayRecord *)left;
  const PlayRecord *right_record = (const PlayRecord *)right;
  const int key_order =
      memcmp(&left_record->key, &right_record->key, sizeof(PlayGroupKey));
  if (key_order != 0) {
    return key_order;
  }
  // The best play of a group first.
  const int result = compare_moves(left_record->play, right_record->play, true);
  return result == -1 ? 0 : 1 - 2 * result;
}

// The tile placements among plays, by group, the best of each group first.
static PlayRecord *create_play_records(const MoveList *plays,
                                       int *num_records) {
  const int num_plays = move_list_get_count(plays);
  PlayRecord *records =
      calloc_or_die((size_t)num_plays + 1, sizeof(PlayRecord));
  *num_records = 0;
  for (int play_idx = 0; play_idx < num_plays; play_idx++) {
    const Move *play = move_list_get_move(plays, play_idx);
    if (move_get_type(play) != GAME_EVENT_TILE_PLACEMENT_MOVE) {
      continue;
    }
    PlayRecord *record = &records[(*num_records)++];
    record->play = play;
    record->key.row = (uint8_t)move_get_row_start(play);
    record->key.col = (uint8_t)move_get_col_start(play);
    record->key.dir = (uint8_t)move_get_dir(play);
    record->key.length = (uint8_t)move_get_tiles_length(play);
    int num_tiles = 0;
    for (int tile_idx = 0; tile_idx < move_get_tiles_length(play); tile_idx++) {
      const MachineLetter tile = move_get_tile(play, tile_idx);
      if (tile != PLAYED_THROUGH_MARKER) {
        record->key.tiles[num_tiles++] =
            get_is_blanked(tile) ? BLANK_MASK : tile;
      }
    }
    sort_letters(record->key.tiles, num_tiles);
  }
  qsort(records, (size_t)*num_records, sizeof(PlayRecord),
        compare_play_records);
  return records;
}

// The wordmap's list of every play has the best of each group that the alpha
// generator lists, and no other. Returns false if there are too many plays.
static bool check_listed_plays(const Game *game, const KWG *alphagram_kwg,
                               MoveList *wmp_plays, MoveList *alpha_plays) {
  generate_plays(game, alphagram_kwg, MOVE_RECORD_ALL, MOVE_SORT_EQUITY,
                 alpha_plays);
  if (move_list_get_count(alpha_plays) == LISTED_PLAYS_TEST_MAX_PLAYS) {
    return false;
  }
  generate_plays(game, NULL, MOVE_RECORD_ALL, MOVE_SORT_EQUITY, wmp_plays);
  int num_wmp_records;
  int num_alpha_records;
  PlayRecord *wmp_records = create_play_records(wmp_plays, &num_wmp_records);
  PlayRecord *alpha_records =
      create_play_records(alpha_plays, &num_alpha_records);
  int wmp_idx = 0;
  for (int alpha_idx = 0; alpha_idx < num_alpha_records; alpha_idx++) {
    if (alpha_idx > 0 &&
        memcmp(&alpha_records[alpha_idx].key, &alpha_records[alpha_idx - 1].key,
               sizeof(PlayGroupKey)) == 0) {
      continue;
    }
    assert(wmp_idx < num_wmp_records);
    assert(compare_moves(wmp_records[wmp_idx].play,
                         alpha_records[alpha_idx].play, true) == -1);
    wmp_idx++;
  }
  assert(wmp_idx == num_wmp_records);
  free(alpha_records);
  free(wmp_records);
  return true;
}

static void test_listed_plays(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -var wordsmog -s1 equity -s2 equity");
  Game *game = config_game_create(config);
  KWG *alphagram_kwg =
      create_alphagram_kwg(player_get_kwg(game_get_player(game, 0)));
  MoveList *best_play = move_list_create(1);
  MoveList *wmp_plays = move_list_create(LISTED_PLAYS_TEST_MAX_PLAYS);
  MoveList *alpha_plays = move_list_create(LISTED_PLAYS_TEST_MAX_PLAYS);
  int num_checked = 0;
  int num_checked_with_blanks = 0;
  game_seed(game, BIG_WORDSMOG_TEST_SEED);
  draw_starting_racks(game);
  for (int turn_idx = 0; !game_over(game); turn_idx++) {
    num_checked +=
        check_listed_plays(game, alphagram_kwg, wmp_plays, alpha_plays);
    // And with one or two blanks and up to two other tiles.
    Game *blank_game = game_duplicate(game);
    const int num_blanks = 1 + turn_idx % 2;
    if (draw_test_rack(blank_game, num_blanks + turn_idx % 3, num_blanks)) {
      num_checked_with_blanks +=
          check_listed_plays(blank_game, alphagram_kwg, wmp_plays, alpha_plays);
    }
    game_destroy(blank_game);
    play_move(get_top_equity_move(game, best_play), game, NULL);
  }
  assert(num_checked >= 3);
  assert(num_checked_with_blanks >= 5);
  move_list_destroy(alpha_plays);
  move_list_destroy(wmp_plays);
  move_list_destroy(best_play);
  kwg_destroy(alphagram_kwg);
  game_destroy(game);
  config_destroy(config);
}

// ----- rollouts -------------------------------------------------------------

static void assert_cross_sets_are_fresh(const Game *game) {
  Game *fresh_game = game_duplicate(game);
  game_gen_all_cross_sets(fresh_game);
  assert_boards_are_equal(game_get_board(game), game_get_board(fresh_game));
  game_destroy(fresh_game);
}

// A sim's rollouts update the cross sets as they play, and take the plays back
// by the squares that changed.
static void test_rollout_cross_sets(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -var wordsmog -s1 equity -s2 equity");
  Game *game = config_game_create(config);
  MoveList *best_play = move_list_create(1);
  game_seed(game, BIG_WORDSMOG_TEST_SEED);
  draw_starting_racks(game);
  while (!game_over(game)) {
    Game *rollout = game_duplicate(game);
    game_enable_rollout_board_undo(rollout);
    game_set_backup_mode(rollout, BACKUP_MODE_SIMULATION);
    int num_plies = 0;
    while (num_plies < 3 && !game_over(rollout)) {
      play_move(get_top_equity_move(rollout, best_play), rollout, NULL);
      assert_cross_sets_are_fresh(rollout);
      num_plies++;
      if (num_plies == 1) {
        // The rest of the plies are taken back with this one.
        game_set_backup_mode(rollout, BACKUP_MODE_OFF);
      }
    }
    game_unplay_last_move(rollout);
    assert_boards_are_equal(game_get_board(rollout), game_get_board(game));
    game_destroy(rollout);
    play_move(get_top_equity_move(game, best_play), game, NULL);
  }
  move_list_destroy(best_play);
  game_destroy(game);
  config_destroy(config);
}

// ----- a change of variant --------------------------------------------------

// A position loaded in the classic game has the same best play in WordSmog as
// one loaded in WordSmog.
static void test_switch_from_classic(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -var classic -s1 equity -s2 equity");
  load_and_exec_config_or_die(config, "cgp " BIG_WORDSMOG_CLASSIC_DEAD_END_CGP);
  load_and_exec_config_or_die(config, "set -var wordsmog");
  load_and_exec_config_or_die(config, "gen");
  Game *switched_game = game_duplicate(config_get_game(config));
  load_and_exec_config_or_die(config, "cgp " BIG_WORDSMOG_CLASSIC_DEAD_END_CGP);
  Game *loaded_game = config_get_game(config);
  assert_boards_are_equal(game_get_board(switched_game),
                          game_get_board(loaded_game));
  MoveList *switched_plays = move_list_create(1);
  MoveList *loaded_plays = move_list_create(1);
  const Move *switched_play =
      get_top_equity_move(switched_game, switched_plays);
  const Move *loaded_play = get_top_equity_move(loaded_game, loaded_plays);
  // 8A A(TSREAIN)BBIVO.
  assert(move_get_score(loaded_play) == int_to_equity(72));
  assert(compare_moves(switched_play, loaded_play, true) == -1);
  move_list_destroy(loaded_plays);
  move_list_destroy(switched_plays);
  game_destroy(switched_game);
  config_destroy(config);
}

// ----- the alphagram lexicon ------------------------------------------------

// The same games come from CSW21's wordmap as from the lexicon of alphagrams
// that WordSmog needs without one.
static void test_alphagram_lexicon(void) {
  Config *alpha_config = config_create_or_die(
      "set -lex CSW21_alpha -wmp false -var wordsmog -s1 equity -s2 equity");
  Config *wmp_config =
      config_create_or_die("set -lex CSW21 -leaves CSW21_alpha -wmp true -var "
                           "wordsmog -s1 equity -s2 equity");
  Game *alpha_game = config_game_create(alpha_config);
  Game *wmp_game = config_game_create(wmp_config);
  const Player *alpha_player = game_get_player(alpha_game, 0);
  const Player *wmp_player = game_get_player(wmp_game, 0);
  assert(player_get_wmp(alpha_player) == NULL);
  assert(player_get_wmp(wmp_player) != NULL);
  MoveList *alpha_play = move_list_create(1);
  MoveList *wmp_play = move_list_create(1);
  for (int game_idx = 0; game_idx < 4; game_idx++) {
    game_reset(alpha_game);
    game_reset(wmp_game);
    game_seed(alpha_game, BIG_WORDSMOG_TEST_SEED + (uint64_t)game_idx);
    game_seed(wmp_game, BIG_WORDSMOG_TEST_SEED + (uint64_t)game_idx);
    draw_starting_racks(alpha_game);
    draw_starting_racks(wmp_game);
    while (!game_over(alpha_game)) {
      assert_boards_are_equal(game_get_board(alpha_game),
                              game_get_board(wmp_game));
      const Move *alpha_best = get_top_equity_move(alpha_game, alpha_play);
      const Move *wmp_best = get_top_equity_move(wmp_game, wmp_play);
      assert(compare_moves(alpha_best, wmp_best, true) == -1);
      if (move_get_type(alpha_best) == GAME_EVENT_TILE_PLACEMENT_MOVE) {
        // A play's words and, most likely phonies, the same tiles one square
        // along are as valid to both.
        FormedWords *alpha_words =
            formed_words_create(game_get_board(alpha_game), alpha_best);
        FormedWords *wmp_words =
            formed_words_create(game_get_board(wmp_game), wmp_best);
        formed_words_populate_player_validities(
            alpha_player, player_get_kwg(alpha_player), alpha_words,
            GAME_VARIANT_WORDSMOG);
        formed_words_populate_player_validities(
            wmp_player, player_get_kwg(wmp_player), wmp_words,
            GAME_VARIANT_WORDSMOG);
        for (int word_idx = 0;
             word_idx < formed_words_get_num_words(alpha_words); word_idx++) {
          assert(formed_words_get_word_valid(alpha_words, word_idx));
          assert(formed_words_get_word_valid(wmp_words, word_idx));
        }
        formed_words_destroy(alpha_words);
        formed_words_destroy(wmp_words);
      }
      play_move(alpha_best, alpha_game, NULL);
      play_move(wmp_best, wmp_game, NULL);
    }
    assert(game_over(wmp_game));
  }
  move_list_destroy(wmp_play);
  move_list_destroy(alpha_play);
  game_destroy(wmp_game);
  game_destroy(alpha_game);
  config_destroy(wmp_config);
  config_destroy(alpha_config);
}

// A player can enter any arrangement of a word's letters, and no other play.
static void test_entered_plays(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -var wordsmog -s1 equity -s2 equity");
  static const struct {
    const char *cgp;
    const char *play;
    error_code_t status;
  } plays[] = {
      // TRIANGLE without its I has seven letters of no word.
      {"15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 TRONGLE/ 0/0 0",
       "8H TRONGLE", ERROR_STATUS_MOVE_VALIDATION_PHONY_WORD_FORMED},
      {"15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 ELNRTUU/ 0/0 0", "8H TNU",
       ERROR_STATUS_SUCCESS},
      {"15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 QZ?RTUU/ 0/0 0", "8H zQ",
       ERROR_STATUS_MOVE_VALIDATION_PHONY_WORD_FORMED},
      {"15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 QZ?RTUU/ 0/0 0", "8H iQ",
       ERROR_STATUS_SUCCESS},
  };
  for (size_t play_idx = 0; play_idx < sizeof(plays) / sizeof(plays[0]);
       play_idx++) {
    char *command = get_formatted_string("cgp %s", plays[play_idx].cgp);
    load_and_exec_config_or_die(config, command);
    free(command);
    ErrorStack *error_stack = error_stack_create();
    ValidatedMoves *moves =
        validated_moves_create(config_get_game(config), 0, plays[play_idx].play,
                               false, false, error_stack);
    assert(error_stack_top(error_stack) == plays[play_idx].status);
    validated_moves_destroy(moves);
    error_stack_destroy(error_stack);
  }
  config_destroy(config);
}

// ----- what a big build's WordSmog refuses and leaves out -------------------

// Writes a game record to a new temporary directory, for the caller to remove.
// Returns the directory and writes the record's path to *path, both for the
// caller to free.
static char *write_game_record(const char *gcg, char **path) {
  char *dir = test_platform_make_temporary_directory("magpie_big_wordsmog_");
  *path = get_formatted_string("%s/game.gcg", dir);
  ErrorStack *error_stack = error_stack_create();
  write_string_to_file(*path, "wb", gcg, error_stack);
  assert(error_stack_is_empty(error_stack));
  error_stack_destroy(error_stack);
  return dir;
}

// Without a wordmap only a lexicon of alphagrams has the words of WordSmog, or
// of another variant with its words.
static void test_lexicon_without_wordmap(const char *variant_name) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp false");
  const error_code_t refusal = ERROR_STATUS_CONFIG_LOAD_WORDSMOG_WITHOUT_WORDS;
  char *set_variant = get_formatted_string("set -var %s", variant_name);
  assert_config_exec_status(config, set_variant, refusal);
  // No later command gets round it.
  assert_config_exec_status(config, "autoplay games 1", refusal);
  assert_config_exec_status(config, "set -w1 true", refusal);
  assert_config_exec_status(config, "set -wmp true", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "set -w2 false", refusal);
  assert_config_exec_status(config, "set -var classic", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "set -lex CSW21_alpha -wmp false",
                            ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, set_variant, ERROR_STATUS_SUCCESS);
  free(set_variant);
  assert_config_exec_status(config, "set -lex CSW21", refusal);
  assert_config_exec_status(config, "set -lex CSW21 -wmp true",
                            ERROR_STATUS_SUCCESS);
  config_destroy(config);

  // Nor does a game record.
  config = config_create_or_die("set -lex CSW21 -wmp false");
  char *gcg = get_formatted_string(
      "#character-encoding UTF-8\n#lexicon CSW21\n#game-type %s\n"
      "#player1 A A\n#player2 B B\n>A: ELNRTUU 8H TNU +6 6\n",
      variant_name);
  char *path;
  char *dir = write_game_record(gcg, &path);
  char *command = get_formatted_string("load %s", path);
  assert_config_exec_status(config, command, refusal);
  // The refused record's variant goes with it, so that commands still work.
  assert(config_get_game_variant(config) == GAME_VARIANT_CLASSIC);
  assert_config_exec_status(config, "new", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, command, refusal);
  assert(config_get_game_variant(config) == GAME_VARIANT_CLASSIC);
  // The app reads a record with no command, which would put the variant back.
  ErrorStack *error_stack = error_stack_create();
  config_parse_gcg_string(config, gcg, config_get_game_history(config),
                          error_stack);
  assert(error_stack_top(error_stack) == refusal);
  error_stack_destroy(error_stack);
  assert(config_get_game_variant(config) == GAME_VARIANT_CLASSIC);
  assert_config_exec_status(config, "new", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "set -wmp true", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, command, ERROR_STATUS_SUCCESS);
  assert(game_get_variant(config_get_game(config)) ==
         get_game_variant_type_from_name(variant_name));
  free(command);
  test_platform_remove_directory_tree(dir);
  free(dir);
  free(path);
  free(gcg);
  config_destroy(config);
}

// Commands that play no game run without the words, convert among them, which
// can make their wordmap.
static void test_commands_without_wordmap(const char *variant_name) {
  char *dir = test_platform_make_temporary_directory("magpie_big_wordsmog_");
  char *lexica_dir = get_formatted_string("%s/lexica", dir);
  const int mkdir_result = cfile_mkdir(lexica_dir);
  assert(mkdir_result == 0);
  char *settings = get_formatted_string("set -path %s:%s -lex CSW21 -wmp false",
                                        dir, DEFAULT_TEST_DATA_PATH);
  Config *config = config_create_or_die(settings);
  const error_code_t refusal = ERROR_STATUS_CONFIG_LOAD_WORDSMOG_WITHOUT_WORDS;
  char *set_variant = get_formatted_string("set -var %s", variant_name);
  assert_config_exec_status(config, set_variant, refusal);
  free(set_variant);
  assert_config_exec_status(config, "version", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "convert dawg2wordmap CSW21",
                            ERROR_STATUS_SUCCESS);
  char *wordmap =
      get_formatted_string("%s/CSW21" WORDMAP_EXTENSION, lexica_dir);
  assert(cfile_access(wordmap, CFILE_ACCESS_EXISTS));
  assert_config_exec_status(config, "generate", refusal);
  assert_config_exec_status(config, "set -wmp true", ERROR_STATUS_SUCCESS);
  assert(config_get_game_variant(config) ==
         get_game_variant_type_from_name(variant_name));
  config_destroy(config);
  free(wordmap);
  free(settings);
  test_platform_remove_directory_tree(dir);
  free(lexica_dir);
  free(dir);
}

// A saved WordSmog setting whose wordmap has gone is ignored with one warning,
// and the settings after it are loaded.
static void test_saved_settings_without_wordmap(const char *variant_name) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp false");
  StringList *warnings = string_list_create();
  char *settings = get_formatted_string("set -var %s -bb 45", variant_name);
  config_load_settings(config, settings, warnings);
  free(settings);
  assert(string_list_get_count(warnings) == 1);
  char *ignored = get_formatted_string("ignored -var %s: ", variant_name);
  assert(has_substring(string_list_get_string(warnings, 0), ignored));
  free(ignored);
  string_list_destroy(warnings);
  assert(config_get_game_variant(config) == GAME_VARIANT_CLASSIC);
  assert(config_get_bingo_bonus(config) == 45);
  assert_config_exec_status(config, "new", ERROR_STATUS_SUCCESS);
  config_destroy(config);
}

// The times that text is in what loading the command prints.
static int count_in_output(Config *config, const char *command,
                           const char *text) {
  char *path = test_platform_make_temporary_file("magpie_big_wordsmog_");
  FILE *stream = cfile_open(path, "we", false);
  assert(stream != NULL);
  io_set_stream_out(stream);
  assert_config_exec_status(config, command, ERROR_STATUS_SUCCESS);
  io_reset_stream_out();
  const int close_result = fclose(stream);
  assert(close_result == 0);
  char *output = get_string_from_file_or_die(path);
  int count = 0;
  for (const char *found = strstr(output, text); found != NULL;
       found = strstr(found + 1, text)) {
    count++;
  }
  free(output);
  (void)remove(path);
  free(path);
  return count;
}

// In a new game, and in the config's, which is made once and then updated.
static void assert_players_have_pat(Config *config, bool expected) {
  load_and_exec_config_or_die(config, "new");
  Game *new_game = config_game_create(config);
  const Game *games[] = {new_game, config_get_game(config)};
  for (int game_idx = 0; game_idx < 2; game_idx++) {
    for (int player_idx = 0; player_idx < 2; player_idx++) {
      const Player *player = game_get_player(games[game_idx], player_idx);
      assert((player_get_pat(player) != NULL) == expected);
    }
  }
  game_destroy(new_game);
}

// WordSmog games leave out PAT, and one line says so.
static void test_played_without_pat(void) {
  const char *message = "wordsmog is played without PAT";
  Config *config = config_create_or_die("set -lex CSW21 -wmp true -pat CSW21");
  assert_players_have_pat(config, true);
  assert(count_in_output(config, "set -var wordsmog", message) == 1);
  assert(players_data_get_data_name(config_get_players_data(config),
                                    PLAYERS_DATA_TYPE_PAT, 0) != NULL);
  assert_players_have_pat(config, false);
  assert(count_in_output(config, "set -numplays 3", message) == 0);
  assert(count_in_output(config, "set -pat none", message) == 0);
  assert(count_in_output(config, "set -pat2 CSW21", message) == 1);
  assert(count_in_output(config, "set -var classic", message) == 0);
  assert(count_in_output(config, "set -pat CSW21", message) == 0);
  assert_players_have_pat(config, true);
  config_destroy(config);

  // Weights that two lexica can't share stop only the classic game.
  config = config_create_or_die(
      "set -l1 CSW21 -l2 NWL20 -wmp true -pat none -var wordsmog");
  assert_config_exec_status(config, "set -pat CSW21", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "new", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "set -var classic",
                            ERROR_STATUS_PAT_INVALID_ROW);
  assert_config_exec_status(config, "set -var lonify", ERROR_STATUS_SUCCESS);
  assert_config_exec_status(config, "new", ERROR_STATUS_SUCCESS);
  config_destroy(config);
}

// A classic game record loaded from WordSmog makes the weights ready, which
// WordSmog had left.
static void test_classic_record_prepares_pat(void) {
  Config *config = config_create_or_die("set -lex CSW21 -wmp true -pat none");
  load_and_exec_config_or_die(config, "set -var wordsmog");
  load_and_exec_config_or_die(config, "set -pat CSW21");
  const PATWeights *pat =
      players_data_get_pat(config_get_players_data(config), 0);
  assert(pat != NULL && !pat->prepared);
  char *path;
  char *dir = write_game_record(
      "#character-encoding UTF-8\n#lexicon CSW21\n#player1 A A\n"
      "#player2 B B\n>A: ELNRTUU 8G TURN +8 8\n",
      &path);
  char *command = get_formatted_string("load %s", path);
  load_and_exec_config_or_die(config, command);
  assert(config_get_game_variant(config) == GAME_VARIANT_CLASSIC);
  pat = players_data_get_pat(config_get_players_data(config), 0);
  assert(pat != NULL && pat->prepared);
  free(command);
  test_platform_remove_directory_tree(dir);
  free(dir);
  free(path);
  config_destroy(config);
}

// The solvers refuse WordSmog, and whoever would use one sims or plays
// statically instead.
static void test_solvers(void) {
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -var wordsmog -s1 equity -s2 equity -r1 best "
      "-r2 best -threads 1");
  load_and_exec_config_or_die(config, "cgp " BIG_WORDSMOG_PRE_ENDGAME_CGP);
  assert_config_exec_status(config, "peg",
                            ERROR_STATUS_PEG_UNSUPPORTED_VARIANT);
  Game *pre_endgame = game_duplicate(config_get_game(config));
  load_and_exec_config_or_die(config, "cgp " BIG_WORDSMOG_ENDGAME_CGP);
  assert_config_exec_status(config, "endgame",
                            ERROR_STATUS_ENDGAME_UNSUPPORTED_VARIANT);
  Game *endgame = game_duplicate(config_get_game(config));
  assert(bag_get_letters(game_get_bag(pre_endgame)) == 1);
  assert(bag_get_letters(game_get_bag(endgame)) == 0);

  // A player told to solve its last turns plays them, without a solve.
  autoplay_solver_reset_max_num_threads();
  load_and_exec_config_or_die(
      config, "set -eplies1 2 -eplies2 2 -pegbag1 1 -pegbag2 1 -pegtopk1 2 "
              "-pegtopk2 2 -pegnested1 false -pegnested2 false");
  load_and_exec_config_or_die(config, "autoplay games 4 -seed 8");
  assert(autoplay_solver_get_max_num_threads() == 0);

  // So does PlayChooser, by a sim if it has win percentages.
  ErrorStack *error_stack = error_stack_create();
  WinPct *win_pcts =
      win_pct_create(DEFAULT_TEST_DATA_PATH, "winpct_english", error_stack);
  assert(error_stack_is_empty(error_stack));
  MoveList *best_play = move_list_create(1);
  for (int case_idx = 0; case_idx < 4; case_idx++) {
    Game *game = case_idx % 2 == 0 ? pre_endgame : endgame;
    const bool has_win_pcts = case_idx >= 2;
    const PlayChooserStrategy strategy = {
        .pre_endgame_eval = PLAY_CHOOSER_EVAL_PEG,
        .endgame_eval = PLAY_CHOOSER_EVAL_ENDGAME,
        .sim_plies = 2,
        .sim_max_candidates = 5,
        .fixed_seconds_per_move = 0.05,
        .win_pcts = has_win_pcts ? win_pcts : NULL,
        .num_threads = 1,
        .seed = 42,
    };
    PlayChooser *play_chooser = play_chooser_create(&strategy);
    Move play;
    play_chooser_choose_move(play_chooser, game, &play, error_stack);
    assert(error_stack_is_empty(error_stack));
    assert(move_get_type(&play) == GAME_EVENT_TILE_PLACEMENT_MOVE);
    assert_play_is_valid(game, &play);
    if (!has_win_pcts) {
      assert(compare_moves_without_equity(
                 &play, get_top_equity_move(game, best_play), true) == -1);
    }
    play_chooser_destroy(play_chooser);
  }
  move_list_destroy(best_play);
  win_pct_destroy(win_pcts);
  error_stack_destroy(error_stack);
  game_destroy(endgame);
  game_destroy(pre_endgame);
  config_destroy(config);
}

// The game of a classic record, whose words WordSmog has too, is analyzed to
// its end, where a classic one is solved.
static void test_analysis(void) {
  char *classic_gcg =
      get_string_from_file_or_die("testdata/gcgs/success_standard.gcg");
  const char *variant = strstr(classic_gcg, GAME_VARIANT_CLASSIC_NAME);
  assert(variant != NULL);
  char *gcg = get_formatted_string("%.*s%s%s", (int)(variant - classic_gcg),
                                   classic_gcg, GAME_VARIANT_WORDSMOG_NAME,
                                   variant + strlen(GAME_VARIANT_CLASSIC_NAME));
  char *path;
  char *dir = write_game_record(gcg, &path);
  Config *config = config_create_or_die(
      "set -lex CSW21 -wmp true -plies 1 -it 30 -numplays 2 -minp 5 -threads 1 "
      "-sinfer false -seed 1 -rlamc false");
  char *command = get_formatted_string("analyze %s", path);
  assert_config_exec_status(config, command, ERROR_STATUS_SUCCESS);
  assert(game_get_variant(config_get_game(config)) == GAME_VARIANT_WORDSMOG);
  char *report_path = get_formatted_string("%s/game_report.txt", dir);
  char *report = get_string_from_file_or_die(report_path);
  // The last turn, of an empty bag, and the end.
  assert(has_substring(report, "\n26,RightBehindYou,OST,D11 (W)OTS,"));
  assert(has_substring(report, "=== Analysis Complete: player=1 turns=13"));
  free(report);
  free(report_path);
  free(command);
  config_destroy(config);
  test_platform_remove_directory_tree(dir);
  free(dir);
  free(path);
  free(gcg);
  free(classic_gcg);
}

#endif // MAGPIE_BIG

void test_big_wordsmog(void) {
#ifdef MAGPIE_BIG
  test_arrangements();
  test_positions();
  test_played_without_pat();
  // NOLINTNEXTLINE(misc-redundant-expression)
  if (BOARD_DIM == DEFAULT_BOARD_DIM) {
    test_listed_plays();
    test_rollout_cross_sets();
    test_switch_from_classic();
    test_alphagram_lexicon();
    test_entered_plays();
    test_lexicon_without_wordmap(GAME_VARIANT_WORDSMOG_NAME);
    test_lexicon_without_wordmap(GAME_VARIANT_LONIFY_NAME);
    test_commands_without_wordmap(GAME_VARIANT_WORDSMOG_NAME);
    test_commands_without_wordmap(GAME_VARIANT_LONIFY_NAME);
    test_saved_settings_without_wordmap(GAME_VARIANT_WORDSMOG_NAME);
    test_saved_settings_without_wordmap(GAME_VARIANT_LONIFY_NAME);
    test_classic_record_prepares_pat();
    test_solvers();
    test_analysis();
  }
#endif
}
