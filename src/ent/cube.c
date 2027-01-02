#include "cube.h"

#include "../util/io_util.h"
#include "equity.h"
#include <stdbool.h>

bool cube_limit_is_valid(const int limit) {
  if (limit == CUBE_LIMIT_OFF) {
    return true;
  }
  return limit >= CUBE_MIN_LIMIT && limit <= CUBE_MAX_LIMIT &&
         (limit & (limit - 1)) == 0;
}

void cube_reset(Cube *cube, const int limit) {
  cube->limit = limit;
  cube->value = 1;
  cube->holder_index = CUBE_NO_PLAYER;
  cube->offer = CUBE_OFFER_NONE;
  cube->doubler_index = CUBE_NO_PLAYER;
  cube->match = (CubeMatch){.target = CUBE_MATCH_OFF};
}

bool cube_is_used(const Cube *cube) { return cube->limit != CUBE_LIMIT_OFF; }

cube_double_status_t cube_get_double_status(const Cube *cube,
                                            const int player_index) {
  if (!cube_is_used(cube)) {
    return CUBE_DOUBLE_NO_CUBE;
  }
  if (cube->offer != CUBE_OFFER_NONE) {
    return CUBE_DOUBLE_ALREADY_OFFERED;
  }
  if (cube_match_is_crawford_game(&cube->match)) {
    return CUBE_DOUBLE_IN_CRAWFORD_GAME;
  }
  if (cube->holder_index == 1 - player_index) {
    return CUBE_DOUBLE_HELD_BY_OPPONENT;
  }
  if (cube->value > cube->limit / 2) {
    return CUBE_DOUBLE_AT_LIMIT;
  }
  return CUBE_DOUBLE_ALLOWED;
}

void cube_double(Cube *cube, const int player_index) {
  if (cube_get_double_status(cube, player_index) != CUBE_DOUBLE_ALLOWED) {
    log_fatal("player %d may not double the cube", player_index + 1);
  }
  cube->offer = CUBE_OFFER_PENDING;
  cube->doubler_index = player_index;
}

void cube_accept(Cube *cube) {
  if (cube->offer != CUBE_OFFER_PENDING) {
    log_fatal("there is no double to accept");
  }
  cube->value *= 2;
  cube->holder_index = 1 - cube->doubler_index;
  cube->offer = CUBE_OFFER_ACCEPTED;
}

void cube_decline(Cube *cube) {
  if (cube->offer != CUBE_OFFER_PENDING) {
    log_fatal("there is no double to decline");
  }
  cube->offer = CUBE_OFFER_DECLINED;
}

void cube_finish_turn(Cube *cube) {
  if (cube->offer == CUBE_OFFER_PENDING || cube->offer == CUBE_OFFER_DECLINED) {
    log_fatal("no turn can follow an unanswered or declined double");
  }
  cube->offer = CUBE_OFFER_NONE;
  cube->doubler_index = CUBE_NO_PLAYER;
}

int cube_get_offered_value(const Cube *cube) { return cube->value * 2; }

int cube_get_points(const Cube *cube, const int player_index,
                    const Equity spread) {
  if (cube->offer == CUBE_OFFER_DECLINED) {
    return cube->doubler_index == player_index ? cube->value : -cube->value;
  }
  if (spread == 0) {
    return 0;
  }
  return spread > 0 ? cube->value : -cube->value;
}

bool cube_match_is_valid(const CubeMatch *match) {
  if (match->target == CUBE_MATCH_OFF) {
    return match->p0_score == 0 && match->crawford == CUBE_CRAWFORD_OFF;
  }
  return match->target > 0 && match->target <= CUBE_MATCH_MAX_TARGET &&
         match->p0_score < match->target && match->p0_score > -match->target;
}

bool cube_matches_are_equal(const CubeMatch *match1, const CubeMatch *match2) {
  return match1->target == match2->target &&
         match1->p0_score == match2->p0_score &&
         match1->crawford == match2->crawford;
}

bool cube_match_is_crawford_game(const CubeMatch *match) {
  return match->crawford == CUBE_CRAWFORD_AHEAD &&
         (cube_match_get_points_needed(match, 0) == 1 ||
          cube_match_get_points_needed(match, 1) == 1);
}

void cube_match_restart(CubeMatch *match) {
  match->p0_score = 0;
  if (match->crawford == CUBE_CRAWFORD_PLAYED) {
    match->crawford = CUBE_CRAWFORD_AHEAD;
  }
}

int cube_match_get_points_needed(const CubeMatch *match,
                                 const int player_index) {
  return player_index == 0 ? match->target - match->p0_score
                           : match->target + match->p0_score;
}

void cube_match_add_points(CubeMatch *match, const int p0_points) {
  if (cube_match_is_crawford_game(match)) {
    match->crawford = CUBE_CRAWFORD_PLAYED;
  }
  const int score = match->p0_score + p0_points;
  if (score > match->target) {
    match->p0_score = match->target;
  } else if (score < -match->target) {
    match->p0_score = -match->target;
  } else {
    match->p0_score = score;
  }
}

int cube_match_get_winner(const CubeMatch *match) {
  if (match->target == CUBE_MATCH_OFF) {
    return CUBE_NO_PLAYER;
  }
  for (int player_index = 0; player_index < 2; player_index++) {
    if (cube_match_get_points_needed(match, player_index) <= 0) {
      return player_index;
    }
  }
  return CUBE_NO_PLAYER;
}
