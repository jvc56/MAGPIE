#ifndef IF_ONLY_EVENT_H
#define IF_ONLY_EVENT_H

#include "../def/game_history_defs.h"
#include "game_history.h"
#include "if_only_move.h"
#include "if_only_notation.h"
#include "if_only_play.h"
#include "move.h"
#include "rack.h"
#include "validated_move.h"
#include <stdbool.h>
#include <stddef.h>

// The If Only flips and swaps (see if_only_move.h) of a game history's events
// and of the validated moves they hold. In the normal build, none has either.

// The flip and swap of the first of the moves, if there is one.
static inline IfOnlyMove
validated_moves_get_if_only(const ValidatedMoves *vms) {
#ifdef MAGPIE_BIG
  if (vms != NULL && validated_moves_get_number_of_moves(vms) > 0) {
    return move_get_if_only(validated_moves_get_move(vms, 0));
  }
#else
  (void)vms;
#endif
  return (IfOnlyMove){0};
}

// The flip and swap of the move that a game event records, if it is one.
static inline IfOnlyMove game_event_get_if_only(const GameEvent *event) {
#ifdef MAGPIE_BIG
  return validated_moves_get_if_only(game_event_get_vms(event));
#else
  (void)event;
  return (IfOnlyMove){0};
#endif
}

// The event's rack once the swap that starts its move is made: the event's own,
// from before it, or *rack_after_swap, which it is then written to.
static inline const Rack *
game_event_get_rack_after_swap(const GameEvent *event, Rack *rack_after_swap) {
  const Rack *rack = game_event_get_const_rack(event);
  const IfOnlyMove if_only = game_event_get_if_only(event);
  if (!if_only_move_has_swap(if_only)) {
    return rack;
  }
  rack_copy(rack_after_swap, rack);
  if_only_swap_on_known_rack(if_only, rack_after_swap);
  return rack_after_swap;
}

// Whether the event is a swap and then a pass, going by the move string it was
// recorded with, as its move may still have to be validated.
static inline bool game_event_is_swap_and_pass(const GameEvent *event) {
#ifdef MAGPIE_BIG
  return game_event_get_type(event) == GAME_EVENT_PASS &&
         if_only_starts_with_swap(game_event_get_cgp_move_string(event));
#else
  (void)event;
  return false;
#endif
}

// Whether the event is a swap and then an exchange whose tiles the record gives
// only the number of, going by its move string as well.
static inline bool
game_event_is_swap_and_unknown_exchange(const GameEvent *event) {
#ifdef MAGPIE_BIG
  const char *move_string = game_event_get_cgp_move_string(event);
  return game_event_get_type(event) == GAME_EVENT_EXCHANGE &&
         if_only_starts_with_swap(move_string) &&
         validated_moves_get_unknown_exchange_count(move_string) > 0;
#else
  (void)event;
  return false;
#endif
}

#endif
