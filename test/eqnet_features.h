#ifndef EQNET_FEATURES_H
#define EQNET_FEATURES_H

#include "../src/ent/board.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/rack.h"

// Research only (lab/eqnet): features shared by eqnetdata and eqnetgames.
enum {
  EQNET_HOOK_FEATURES = 18,
};

// The hook features of a move: see the definition.
void eqnet_hook_features(const Board *pre, const Board *post,
                         const LetterDistribution *ld, const Rack *unseen,
                         const Rack *leave, double *hook);

// The -pat setting for the harnesses: $EQNET_PAT, or auto.
const char *eqnet_pat_setting(void);

#endif
