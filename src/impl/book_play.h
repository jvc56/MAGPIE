#ifndef BOOK_PLAY_H
#define BOOK_PLAY_H

#include "../ent/game.h"
#include "../ent/move.h"
#include "../ent/opening_book.h"
#include <stdbool.h>

// Puts the book's best play for the rack of the player on turn into move, with
// the equity a static player gives it: its score plus the player's leave
// value. Returns false if the board is not empty, the rack is not full or the
// book has no play for it. The caller checks once that the book was made for
// the game (opening_book_matches_game) and that this is the game's first turn,
// the only one the book's simulations measured.
bool book_play_get_best(const OpeningBook *book, const Game *game, Move *move);

// Whether game is at its first turn: nothing played, passed, exchanged or
// challenged off yet.
bool book_play_is_first_turn(const Game *game);

#endif
