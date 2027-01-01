#ifndef GAME_HISTORY_H
#define GAME_HISTORY_H

#include "../def/board_defs.h"
#include "../def/game_defs.h"
#include "../def/game_history_defs.h"
#include "../util/io_util.h"
#include "../util/string_util.h"
#include "cube.h"
#include "endgame_results.h"
#include "inference_results.h"
#include "letter_distribution.h"
#include "move.h"
#include "rack.h"
#include "sim_results.h"
#include "validated_move.h"

#define PLAYER_ONE_DEFAULT_NAME "Player 1"
#define PLAYER_TWO_DEFAULT_NAME "Player 2"

typedef struct GameEvent GameEvent;

void game_event_set_type(GameEvent *event, game_event_t event_type);
game_event_t game_event_get_type(const GameEvent *event);

void game_event_set_player_index(GameEvent *event, int player_index);
int game_event_get_player_index(const GameEvent *event);

void game_event_set_cumulative_score(GameEvent *event, Equity cumulative_score);
Equity game_event_get_cumulative_score(const GameEvent *event);

void game_event_set_score_adjustment(GameEvent *event, Equity score_adjustment);
Equity game_event_get_score_adjustment(const GameEvent *event);

// The move's score as recorded: in a GCG, as the players wrote it. The
// players' totals follow from it.
void game_event_set_move_score(GameEvent *event, Equity move_score);
Equity game_event_get_move_score(const GameEvent *event);

// The score the board gives the move, found when the event is validated. A
// GCG may record another score for a play (a misscored play), which loading
// keeps (see gcg_scores_t): the event is then misscored. Set after the
// recorded score. Without a misscore, the calculated score is the recorded
// one.
void game_event_set_calculated_move_score(GameEvent *event,
                                          Equity calculated_move_score);
Equity game_event_get_calculated_move_score(const GameEvent *event);
bool game_event_is_misscored(const GameEvent *event);

void game_event_set_cgp_move_string(GameEvent *event, char *cgp_move_string);
const char *game_event_get_cgp_move_string(const GameEvent *event);

// The rack's known tiles. A record can give some or all of a rack's tiles as
// unknown ('_' in a GCG): the rack then holds only the known ones, and the
// event counts the unknown ones apart.
Rack *game_event_get_rack(GameEvent *event);
const Rack *game_event_get_const_rack(const GameEvent *event);

void game_event_set_num_unknown_rack_tiles(GameEvent *event,
                                           int num_unknown_rack_tiles);
int game_event_get_num_unknown_rack_tiles(const GameEvent *event);

Rack *game_event_get_after_event_player_on_turn_rack(GameEvent *event);
Rack *game_event_get_after_event_player_off_turn_rack(GameEvent *event);

void game_event_set_vms(GameEvent *event, ValidatedMoves *vms);
ValidatedMoves *game_event_get_vms(const GameEvent *event);

// The move_list/sim_results/inference_results/endgame_results generated
// for the position this event represents, if any were live (and valid)
// when the event was committed. Each setter takes ownership of (and
// destroys any previously-set) the given object; pass a fresh duplicate,
// never a pointer also owned elsewhere (e.g. a live Config field).
void game_event_set_move_list(GameEvent *event, MoveList *move_list);
MoveList *game_event_get_move_list(const GameEvent *event);

void game_event_set_sim_results(GameEvent *event, SimResults *sim_results);
SimResults *game_event_get_sim_results(const GameEvent *event);

void game_event_set_inference_results(GameEvent *event,
                                      InferenceResults *inference_results);
InferenceResults *game_event_get_inference_results(const GameEvent *event);

void game_event_set_endgame_results(GameEvent *event,
                                    EndgameResults *endgame_results);
EndgameResults *game_event_get_endgame_results(const GameEvent *event);

void game_event_set_note(GameEvent *event, const char *note);
const char *game_event_get_note(const GameEvent *event);
// Whether the event is a play, an exchange or a pass.
bool game_event_is_move_type(const GameEvent *event);
int game_event_get_turn_value(const GameEvent *event);

// Whether the player's turn, which this event took, began with a double that
// was accepted (see cube.h). Only a play, an exchange or a pass takes a turn.
void game_event_set_began_with_double(GameEvent *event, bool began_with_double);
bool game_event_get_began_with_double(const GameEvent *event);

typedef struct GameHistory GameHistory;

GameHistory *game_history_create(void);
GameHistory *game_history_duplicate(const GameHistory *gh_orig);
void game_history_destroy(GameHistory *game_history);
// Initial position is optional; histories without one start on an empty board.
void game_history_set_initial_cgp(GameHistory *history, const char *cgp);
const char *game_history_get_initial_cgp(const GameHistory *history);
void game_history_set_initial_racks(GameHistory *history, const Rack *first,
                                    const Rack *second, bool bag_empty);
// Only complete, nonempty starting racks can supply final penalties: seven
// tiles, or fewer with an empty starting bag, before the player takes a turn.
// num_events selects the replay prefix; later history does not invalidate it.
const Rack *game_history_get_unplayed_initial_rack(const GameHistory *history,
                                                   int player_index,
                                                   int num_events);

void game_history_reset(GameHistory *game_history);

void game_history_set_title(GameHistory *history, const char *title);
const char *game_history_get_title(const GameHistory *history);

void game_history_set_description(GameHistory *history,
                                  const char *description);
const char *game_history_get_description(const GameHistory *history);

void game_history_set_id_auth(GameHistory *history, const char *id_auth);
const char *game_history_get_id_auth(const GameHistory *history);

void game_history_set_uid(GameHistory *history, const char *uid);
const char *game_history_get_uid(const GameHistory *history);

void game_history_set_lexicon_name(GameHistory *history,
                                   const char *lexicon_name);
const char *game_history_get_lexicon_name(const GameHistory *history);

void game_history_set_ld_name(GameHistory *history, const char *ld_name);
const char *game_history_get_ld_name(const GameHistory *history);

void game_history_set_game_variant(GameHistory *history,
                                   game_variant_t game_variant);
game_variant_t game_history_get_game_variant(const GameHistory *history);

// The limit of the game's doubling cube, or CUBE_LIMIT_OFF for a game without
// one.
void game_history_set_cube_limit(GameHistory *history, int cube_limit);
int game_history_get_cube_limit(const GameHistory *history);
// The match the game is part of, with its score before the game. Its target is
// CUBE_MATCH_OFF in a game that is part of none.
void game_history_set_cube_match(GameHistory *history, const CubeMatch *match);
const CubeMatch *game_history_get_cube_match(const GameHistory *history);
// The double at the end of the history that no turn has followed yet. A turn
// added after an accepted one keeps it instead (see
// game_event_set_began_with_double). The doubler's rack, when known, is that
// player's last rack, which goes away along with the double.
void game_history_set_last_offer(GameHistory *history, cube_offer_t offer,
                                 int doubler_index);
cube_offer_t game_history_get_last_offer(const GameHistory *history);
int game_history_get_last_doubler(const GameHistory *history);
// Whether the last offer belongs to the position the history is at, and not to
// a later one.
bool game_history_is_at_last_offer(const GameHistory *history);
// The cube at the position the history is at. Returns false if the history has
// a double that the rules don't allow; the cube is then as it was before it.
bool game_history_get_cube(const GameHistory *history, Cube *cube);
// The same before the event at event_index, and before any double at the start
// of its turn, wherever in the game the history is.
bool game_history_get_cube_before_event(const GameHistory *history,
                                        int event_index, Cube *cube);

void game_history_set_board_layout_name(GameHistory *history,
                                        const char *board_layout);
const char *game_history_get_board_layout_name(const GameHistory *history);

// Whether the equities of the history's moves leave out the pool shift, for a
// history whose moves' equities nothing reads. An exact shift visits every
// draw from the bag, some 100 ms for a play that keeps few tiles early in the
// game, and each move is valued again whenever the game is replayed. It
// outlives game_history_reset, as a setting of the history and not the game.
void game_history_set_ignores_pool_shift(GameHistory *game_history,
                                         bool ignores_pool_shift);
bool game_history_get_ignores_pool_shift(const GameHistory *game_history);
void game_history_set_waiting_for_final_pass_or_challenge(
    GameHistory *game_history, bool waiting_for_final_pass_or_challenge);
bool game_history_get_waiting_for_final_pass_or_challenge(
    const GameHistory *game_history);

int game_history_get_num_events(const GameHistory *history);
int game_history_get_num_played_events(const GameHistory *game_history);

GameEvent *game_history_get_event(const GameHistory *history, int event_index);

GameEvent *game_history_add_game_event(GameHistory *game_history,
                                       ErrorStack *error_stack);

// Discards the events after the played ones. A player whose turn is among them
// also loses their last rack and their rack to draw before the game ends, which
// belong to the discarded line of play.
void game_history_truncate_to_played_events(GameHistory *game_history);

const char *game_history_player_get_name(const GameHistory *game_history,
                                         int player_index);

const char *game_history_player_get_nickname(const GameHistory *game_history,
                                             int player_index);
Rack *game_history_player_get_last_rack(GameHistory *game_history,
                                        int player_index);
const Rack *
game_history_player_get_last_rack_const(const GameHistory *game_history,
                                        int player_index);
Rack *game_history_player_get_rack_to_draw_before_pass_out_game_end(
    GameHistory *game_history, int player_index);
void game_history_player_reset_last_rack(GameHistory *history,
                                         int player_index);
void game_history_player_reset_names(GameHistory *history, int player_index,
                                     const char *name, const char *nickname);
void game_history_player_reset(GameHistory *history, int player_index,
                               const char *name, const char *nickname);
void game_history_switch_names(GameHistory *history);
int game_history_get_most_recent_move_event_index(
    const GameHistory *game_history);

void game_history_next(GameHistory *game_history, ErrorStack *error_stack);
void game_history_previous(GameHistory *game_history, ErrorStack *error_stack);
void game_history_goto(GameHistory *game_history, int num_events_to_play,
                       ErrorStack *error_stack);

void game_history_insert_challenge_bonus_game_event(GameHistory *game_history,
                                                    int player_index,
                                                    Equity score_adjustment,
                                                    ErrorStack *error_stack);
void game_history_remove_challenge_bonus_game_event(GameHistory *game_history);
void game_history_trim_trailing_overtime_penalties(GameHistory *game_history);

void string_builder_add_gcg_filename(StringBuilder *sb,
                                     const GameHistory *game_history, int i);
void game_history_set_gcg_filename(GameHistory *game_history,
                                   const char *new_gcg_filename);
const char *game_history_get_gcg_filename(const GameHistory *game_history);
void game_history_set_note_for_most_recent_event(
    const GameHistory *game_history, const char *note);
const char *
game_history_get_note_for_most_recent_event(const GameHistory *game_history);

#endif