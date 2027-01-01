#ifndef GAMEPLAY_H
#define GAMEPLAY_H

#include "../def/game_history_defs.h"
#include "../def/move_defs.h"
#include "../ent/bag.h"
#include "../ent/best_move_carry.h"
#include "../ent/game.h"
#include "../ent/game_history.h"
#include "../ent/move.h"
#include "../ent/move_undo.h"
#include "../ent/rack.h"
#include "../ent/sim_args.h"
#include "move_gen.h"
#include <stdbool.h>

void draw_starting_racks(const Game *game);
Equity calculate_end_rack_points(const Rack *rack,
                                 const LetterDistribution *ld);
Equity calculate_end_rack_penalty(const Rack *rack,
                                  const LetterDistribution *ld);
void play_move(const Move *move, Game *game, Rack *leave);
void play_move_no_cross_set_update(const Move *move, Game *game, Rack *leave);
void play_move_without_drawing_tiles(const Move *move, Game *game);
void set_random_rack(const Game *game, int player_index,
                     const Rack *known_rack);
// As set_random_rack for a player who has just exchanged. known_rack is the
// tiles the player kept. The rest of the rack is drawn from the bag without
// exchanged, the tiles the player threw back, which stay in the bag.
void set_random_rack_after_exchange(const Game *game, int player_index,
                                    const Rack *known_rack,
                                    const Rack *exchanged);
const Move *get_top_equity_move(Game *game, MoveList *move_list);
// get_top_equity_move, starting from and adding to the best moves remembered
// in best_move_carry (see best_move_carry.h). The move is the same.
const Move *get_top_equity_move_with_carry(Game *game, MoveList *move_list,
                                           BestMoveCarry *best_move_carry);
const Move *get_top_move_for_player_on_turn(Game *game, MoveList *move_list,
                                            bool record_all);
Move *get_top_equity_move_for_inferences(Game *game, MoveList *move_list,
                                         Equity target_equity,
                                         Equity anchor_equity_cutoff);
void generate_moves_for_game_override_record_type(
    const MoveGenArgs *args, move_record_t move_record_type);
void generate_moves_for_game(const MoveGenArgs *args);
void draw_to_full_rack(const Game *game, int player_index);
void draw_leave_from_bag(Bag *bag, int player_draw_index, Rack *rack_to_update,
                         const Rack *rack_to_draw);
void get_leave_for_move(const Move *move, const Game *game, Rack *leave);
void return_rack_to_bag(const Game *game, int player_index);
// The tiles left in the bag once play, not yet played, has drawn: a tile
// placement draws as many as it places, or all the bag has; an exchange or a
// pass leaves the count as it is.
int bag_letters_after_play(const Bag *bag, const Move *play);
Equity get_leave_value_for_move(const KLV *klv, const Move *move, Rack *rack);
// The value to player_index of keeping leave from a rack of tiles_on_rack
// tiles: the leave's value and its pool shift (see pool_shift.h).
Equity get_shifted_leave_value(const Game *game, int player_index,
                               const Rack *leave, int tiles_on_rack);
// The value to the player of the tiles a play of theirs keeps, with its pool
// shift (see pool_shift.h), for a play not yet played.
Equity get_leftover_value_for_move(const Game *game, int player_index,
                                   const Move *move);
// Takes back the last move, a phony, and passes the turn to its challenger.
// When that is the last scoreless turn allowed, the game ends; the scores don't
// have the end rack penalties. An If Only swap that started the move stands, so
// make it again (if_only_play_swap).
void return_phony_letters(Game *game);

// Cross-set update for move affected squares
void update_cross_set_for_move(const Move *move, const Game *game);

// Incremental play/unplay functions for endgame solver optimization
void play_move_incremental(const Move *move, Game *game, MoveUndo *undo);
// Like play_move_incremental, but a tile placement leaves the anchors and
// cross-sets around the move stale and marks the board's cross-sets invalid.
// Before anything reads them, update_deferred_move_into_undo must run for
// this move and for every other deferred move still on the board.
void play_move_incremental_deferred(const Move *move, Game *game,
                                    MoveUndo *undo);
void unplay_move_incremental(Game *game, const MoveUndo *undo);
void play_move_endgame_outplay(const Move *move, Game *game, MoveUndo *undo);
void update_cross_sets_after_unplay(const Move *move, const Game *game);

// MoveUndo-based cross-set update for the move region (forward, lazy).
// Saves the previous contents of every square it modifies into the same
// undo, so unplay_move_incremental's square restore reverts the cross-set
// updates exactly — no recompute is needed after unplay.
void update_cross_set_for_move_from_undo(MoveUndo *undo, const Game *game);

// Updates the anchors and cross-sets around the move recorded in move_undo,
// which was played with play_move_incremental_deferred and is still on the
// board. Every square written is saved into save_undo, the undo of the most
// recent move, so unplaying that move restores them. Later moves may be on
// the board too: the update reads the board as it is now.
void update_deferred_move_into_undo(const MoveUndo *move_undo,
                                    MoveUndo *save_undo, const Game *game);

// Called at the initial position and after each event. Borrowed game/history
// are valid only during the callback. Return false to stop normally; errors
// from replay itself are reported through error_stack.
// Callback snapshots include tile ownership for recorded placements.
typedef bool (*GameHistoryCallback)(const GameHistory *game_history,
                                    const Game *game, int event_index,
                                    void *user_data);
// Validates a move of game_history, played or about to be, in the position in
// game. Its equity leaves out the pool shift for a history that ignores it
// (game_history_set_ignores_pool_shift).
ValidatedMoves *game_history_validate_move(const GameHistory *game_history,
                                           const Game *game, int player_index,
                                           const char *move_string,
                                           bool allow_phonies,
                                           ErrorStack *error_stack);
void game_replay_history(GameHistory *game_history, Game *game,
                         GameHistoryCallback callback, void *user_data,
                         ErrorStack *error_stack);
// Event index 0 selects the start; N selects the position after event N.
// Validating keeps a play's recorded score where the board gives another,
// as GCG_SCORES_RECORDED does.
void game_play_n_events(GameHistory *game_history, Game *game,
                        int num_events_to_play, bool validate,
                        ErrorStack *error_stack);
// game_play_n_events, validating, with a choice of what a play whose
// recorded score isn't the board's does: kept, or an error.
void game_play_n_events_validating_scores(GameHistory *game_history, Game *game,
                                          int num_events_to_play,
                                          gcg_scores_t scores,
                                          ErrorStack *error_stack);
bool game_history_contains_end_rack_penalty_event(
    const GameHistory *game_history);

#endif
