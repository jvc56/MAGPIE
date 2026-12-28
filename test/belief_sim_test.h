#ifndef BELIEF_SIM_TEST_H
#define BELIEF_SIM_TEST_H

// On demand, as it needs data/lexica/NWL23.belief and .beliefobs, which the
// test data does not have: the belief networks infer the same from a record
// kept move by move (belief_sim_infer_record), as autoplay keeps it, as from
// the game's history, and whatever the opponent holds.
void test_belief_sim_record(void);

#endif
