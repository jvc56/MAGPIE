#ifndef BAI_RESULT_H
#define BAI_RESULT_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
  BAI_RESULT_STATUS_NONE,
  BAI_RESULT_STATUS_THRESHOLD,
  BAI_RESULT_STATUS_WIN_PCT_CUTOFF,
  BAI_RESULT_STATUS_SAMPLE_LIMIT,
  BAI_RESULT_STATUS_TIMEOUT,
  BAI_RESULT_STATUS_USER_INTERRUPT,
  // The player's movegen budget for the move ran out (-movebudget).
  BAI_RESULT_STATUS_MOVEGEN_BUDGET,
} bai_result_status_t;

typedef struct BAIResult BAIResult;

void bai_result_reset(BAIResult *bai_result, double time_limit_seconds);
BAIResult *bai_result_create(void);
BAIResult *bai_result_duplicate(const BAIResult *bai_result);
void bai_result_destroy(BAIResult *bai_result);
void bai_result_set_best_arm(BAIResult *bai_result, int best_arm);
int bai_result_get_best_arm(const BAIResult *bai_result);
// Samples in the final statistics, which excludes any sample still in flight
// when the sim stopped.
void bai_result_set_num_samples(BAIResult *bai_result, uint64_t num_samples);
uint64_t bai_result_get_num_samples(const BAIResult *bai_result);
bai_result_status_t bai_result_get_status(BAIResult *bai_result);
// Sets `status` unless a status is already set, which stands.
void bai_result_set_status_if_none(BAIResult *bai_result,
                                   bai_result_status_t status);
void bai_result_set_status(BAIResult *bai_result,
                           const bai_result_status_t status);
bai_result_status_t bai_result_set_and_get_status(BAIResult *bai_result,
                                                  bool user_interrupt);
double bai_result_get_elapsed_seconds(const BAIResult *bai_result);
void bai_result_stop_timer(BAIResult *bai_result);
// Whether the choice was still hard at the time limit, so that bai() ran past
// it (see BAIOverrunOptions).
void bai_result_set_ran_past_limit(BAIResult *bai_result);
bool bai_result_get_ran_past_limit(const BAIResult *bai_result);
double bai_result_get_time_limit_seconds(const BAIResult *bai_result);

#endif
