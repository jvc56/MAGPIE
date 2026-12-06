#include "opening_game.h"

#include "../def/game_defs.h"
#include "../def/players_data_defs.h"
#include "../def/rack_defs.h"
#include "../ent/board_layout.h"
#include "../ent/game.h"
#include "../ent/letter_distribution.h"
#include "../ent/opening_move.h"
#include "../ent/players_data.h"
#include "../ent/validated_move.h"
#include "../util/io_util.h"
#include "gameplay.h"
#include "rack_draw.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OPENING_EXCHANGE_PREFIX "(exch "

enum {
  // Longer than any play of RACK_SIZE tiles in either notation.
  OPENING_MAX_PLAY_BYTES = 64,
};

struct OpeningGame {
  PlayersData *players_data;
  LetterDistribution *ld;
  BoardLayout *layout;
  Game *game;
};

void opening_game_destroy(OpeningGame *opening_game) {
  if (opening_game == NULL) {
    return;
  }
  game_destroy(opening_game->game);
  board_layout_destroy(opening_game->layout);
  ld_destroy(opening_game->ld);
  players_data_destroy(opening_game->players_data);
  free(opening_game);
}

OpeningGame *opening_game_create(const char *data_paths, const char *lexicon,
                                 const char *ld_name, const char *layout_name,
                                 const char *variant_name, int bingo_bonus,
                                 ErrorStack *error_stack) {
  const game_variant_t variant = get_game_variant_type_from_name(variant_name);
  if (variant == GAME_VARIANT_UNKNOWN) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONVERT_MALFORMED_OPENINGS,
        get_formatted_string("unknown game variant '%s'", variant_name));
    return NULL;
  }
  OpeningGame *opening_game =
      (OpeningGame *)calloc_or_die(1, sizeof(OpeningGame));
  opening_game->players_data = players_data_create(false);
  players_data_set(opening_game->players_data, PLAYERS_DATA_TYPE_KWG,
                   data_paths, lexicon, lexicon, false, error_stack);
  if (error_stack_is_empty(error_stack)) {
    opening_game->ld = ld_create(data_paths, ld_name, error_stack);
  }
  if (error_stack_is_empty(error_stack)) {
    opening_game->layout = board_layout_create();
    board_layout_load(opening_game->layout, data_paths, layout_name,
                      error_stack);
  }
  if (!error_stack_is_empty(error_stack)) {
    opening_game_destroy(opening_game);
    return NULL;
  }
  const GameArgs game_args = {.players_data = opening_game->players_data,
                              .board_layout = opening_game->layout,
                              .ld = opening_game->ld,
                              .game_variant = variant,
                              .bingo_bonus = bingo_bonus,
                              .seed = 0};
  opening_game->game = game_create(&game_args);
  return opening_game;
}

const Game *opening_game_get_game(const OpeningGame *opening_game) {
  return opening_game->game;
}

bool opening_game_set_rack(const OpeningGame *opening_game,
                           const char *rack_string) {
  const Game *game = opening_game->game;
  return_rack_to_bag(game, 0);
  return draw_rack_string_from_bag(game, 0, rack_string) == RACK_SIZE;
}

// Writes `play` in the notation move validation reads into `out`: an
// exchange "(exch TILES)" becomes "ex TILES", and anything else is unchanged.
static bool opening_play_to_move_string(const char *play, char *out,
                                        size_t out_bytes) {
  const size_t length = strlen(play);
  const size_t prefix_length = strlen(OPENING_EXCHANGE_PREFIX);
  if (length >= out_bytes) {
    return false;
  }
  if (strncmp(play, OPENING_EXCHANGE_PREFIX, prefix_length) != 0) {
    memcpy(out, play, length + 1);
    return true;
  }
  if (length <= prefix_length + 1 || play[length - 1] != ')') {
    return false;
  }
  const int tiles_length = (int)(length - prefix_length - 1);
  (void)snprintf(out, out_bytes, "ex %.*s", tiles_length, play + prefix_length);
  return true;
}

bool opening_game_encode_play(const OpeningGame *opening_game, const char *play,
                              OpeningMove *opening, ErrorStack *error_stack) {
  char move_string[OPENING_MAX_PLAY_BYTES];
  if (!opening_play_to_move_string(play, move_string, sizeof(move_string))) {
    return false;
  }
  ValidatedMoves *validated_moves = validated_moves_create(
      opening_game->game, 0, move_string, false, false, error_stack);
  const bool encoded =
      error_stack_is_empty(error_stack) &&
      validated_moves_get_number_of_moves(validated_moves) == 1 &&
      opening_move_encode(validated_moves_get_move(validated_moves, 0),
                          opening);
  validated_moves_destroy(validated_moves);
  return encoded;
}
