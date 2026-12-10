#ifndef SIM_DEFS_H
#define SIM_DEFS_H

enum {
  MAX_PLIES = 25,
};

// Research (lab/bingo_window): SimArgs.endgame_rollout, how a rollout whose
// bag has emptied plays on to the end of the game.
typedef enum {
  SIM_ENDGAME_ROLLOUT_OFF,
  SIM_ENDGAME_ROLLOUT_GREEDY,
  SIM_ENDGAME_ROLLOUT_SOLVE,
  // A top-K greedy search (see topk_search.h).
  SIM_ENDGAME_ROLLOUT_TOPK,
} sim_endgame_rollout_t;

#endif