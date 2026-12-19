#ifndef GCG_SCORES_TEST_H
#define GCG_SCORES_TEST_H

// A CSW24 game, the start of a real one, recording some plays' scores as the
// players kept them, not as the board scores them: GI.KO 40 (the board's 41),
// a phony taken off for its recorded 40, G.EEK 32 (30) and TRIAD 23 (24).
extern const char *const MISSCORED_TEST_GCG;

void test_gcg_scores(void);

#endif
