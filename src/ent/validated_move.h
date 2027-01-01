#ifndef VALIDATED_MOVE_H
#define VALIDATED_MOVE_H

#include "../def/game_history_defs.h"
#include "../def/validated_move_defs.h"
#include "../util/io_util.h"
#include "game.h"
#include "letter_distribution.h"
#include "move.h"
#include "pat_eval.h"
#include "words.h"
#include <stdbool.h>

typedef struct ValidatedMoves ValidatedMoves;

ValidatedMoves *validated_moves_create(const Game *game, int player_index,
                                       const char *moves_string,
                                       bool allow_phonies,
                                       bool allow_playthrough,
                                       ErrorStack *error_stack);
// Sets tiles_played_rack to the tiles that the move of move_string (a tile
// placement or an exchange, played through tiles allowed) takes from the
// rack of the player on the game's board, without checking that the rack
// holds them. Returns false, with the rack empty, for a pass or a move that
// doesn't validate that far.
bool validated_moves_get_rack_tiles(const Game *game, int player_index,
                                    const char *move_string,
                                    Rack *tiles_played_rack);
// The number of tiles of an exchange that a game record gives by its count
// alone, as the move string "ex 5" (see move_set_as_unknown_exchange), also
// after an If Only swap, or 0 for any other move string.
int validated_moves_get_unknown_exchange_count(const char *move_string);
// The validated move of an exchange of num_tiles_exchanged tiles, none of
// them known: from 1 to RACK_SIZE tiles, from a bag that allows an exchange.
// Pushes an error otherwise, and the caller still owns what it returns.
ValidatedMoves *validated_moves_create_unknown_exchange(
    const Game *game, int num_tiles_exchanged, ErrorStack *error_stack);
// The same after the If Only swap that move_string, player_index's, starts
// with.
ValidatedMoves *validated_moves_create_unknown_exchange_after_swap(
    const Game *game, int player_index, const char *move_string,
    int num_tiles_exchanged, ErrorStack *error_stack);
ValidatedMoves *validated_moves_duplicate(const ValidatedMoves *vms_orig);
void validated_moves_destroy(ValidatedMoves *vms);

int validated_moves_get_number_of_moves(const ValidatedMoves *vms);
const Move *validated_moves_get_move(const ValidatedMoves *vms, int i);
const FormedWords *validated_moves_get_formed_words(const ValidatedMoves *vms,
                                                    int i);

bool validated_moves_is_phony(const ValidatedMoves *vms, int vm_index);

// Puts each exchange's tiles in the move generator's order (see
// move_sort_exchange_tiles), so that the moves compare equal to generated
// ones. Moves become game events in the order typed, so only callers that
// look moves up among generated ones sort them.
void validated_moves_sort_exchange_tiles(ValidatedMoves *vms);

// Adds the moves of vms that ml does not hold yet to ml, which must be
// sorted, each once. An exchange is matched in its tile order, so sort vms
// first (validated_moves_sort_exchange_tiles). new_moves, if not NULL, gets
// for each move of vms whether this call added it (false for one already in
// ml or earlier in vms). Returns the number of moves added.
int validated_moves_add_to_sorted_move_list(const ValidatedMoves *vms,
                                            MoveList *ml, bool *new_moves);
void validated_moves_set_rack_to_played_letters(const ValidatedMoves *vms,
                                                int i, Rack *rack_to_set);
// Loads pat_eval_ctx for the moves of player_index in game as the move
// generator values them, or disables it (see validated_move.c).
void pat_eval_context_load_for_mover(PATEvalContext *pat_eval_ctx,
                                     const Game *game, int player_index);

#endif
