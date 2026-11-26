#ifndef EQNET_FEATURES_H
#define EQNET_FEATURES_H

#include "../src/ent/board.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/rack.h"
#include <stdbool.h>

// Research only (lab/eqnet): features shared by eqnetdata and eqnetgames.
enum {
  EQNET_HOOK_FEATURES = 18,
  EQNET_BINGO_FEATURES = 6,
  EQNET_BINGO_FEATURES2 = 12,
};

// The hook features of a move: see the definition.
void eqnet_hook_features(const Board *pre, const Board *post,
                         const LetterDistribution *ld, const Rack *unseen,
                         const Rack *leave, double *hook);

// Bingo-window features of a board for a player who has not seen unseen's
// tiles: see the definition.
void eqnet_bingo_features(const Board *board, const LetterDistribution *ld,
                          const Rack *unseen, double *bingo);

// A second, larger set of bingo-window features: see the definition.
void eqnet_bingo_features2(const Board *board, const LetterDistribution *ld,
                           const Rack *unseen, double *out);

// Attribution studies: see the definition.
void eqnet_bingo_set_filter(double tight_share, int max_tight);
double *eqnet_bingo_get_tally(void);
void eqnet_bingo_set_skip_infeasible(bool skip);

// The leave of move from rack (tiles kept, exchanges included).
void eqnet_move_leave(const Move *move, const Rack *rack, Rack *leave);

// The -pat setting for the harnesses: $EQNET_PAT, or auto.
const char *eqnet_pat_setting(void);

#endif
