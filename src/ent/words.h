#ifndef WORDS_H
#define WORDS_H

#include "../def/game_defs.h"
#include "board.h"
#include "kwg.h"
#include "move.h"
#include "player.h"
#include "wmp.h"
#include "wordsmog_words.h"
#include <stddef.h>
#include <stdint.h>

typedef struct FormedWords FormedWords;

FormedWords *formed_words_create(Board *board, const Move *move);
FormedWords *formed_words_duplicate(const FormedWords *fw);
void formed_words_destroy(FormedWords *fw);

int formed_words_get_num_words(const FormedWords *fw);
const MachineLetter *formed_words_get_word(const FormedWords *fw,
                                           int word_index);
int formed_words_get_word_length(const FormedWords *fw, int word_index);
bool formed_words_get_word_valid(const FormedWords *fw, int word_index);
int formed_words_get_word_letter(const FormedWords *fw, int word_index,
                                 int letter_index);

// populate the validity of the formed words passed in, under the variant's
// rules for what counts as a word.
void formed_words_populate_validities(const KWG *kwg, FormedWords *ws,
                                      game_variant_t variant);

#ifdef MAGPIE_BIG
void formed_words_set_word_valid(FormedWords *fw, int word_index, bool valid);
#endif

// As formed_words_populate_validities, for the words of player, whose word
// graph is kwg. In a big build they come from its wordmap in WordSmog.
static inline void
formed_words_populate_player_validities(const Player *player, const KWG *kwg,
                                        FormedWords *ws,
                                        game_variant_t variant) {
#ifdef MAGPIE_BIG
  const WMP *wmp =
      game_variant_is_wordsmog(variant) ? wordsmog_get_wmp(player) : NULL;
  if (wmp != NULL) {
    for (int word_idx = 0; word_idx < formed_words_get_num_words(ws);
         word_idx++) {
      formed_words_set_word_valid(
          ws, word_idx,
          wordsmog_wmp_has_word(wmp, formed_words_get_word(ws, word_idx),
                                formed_words_get_word_length(ws, word_idx)));
    }
    return;
  }
#else
  (void)player;
#endif
  formed_words_populate_validities(kwg, ws, variant);
}

#endif
