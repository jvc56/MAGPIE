#include "checkpoint.h"

#include "../compat/cpthread.h"
#include "../compat/cpthread_defs.h"
#include "../util/io_util.h"
#include "thread_control.h"
#include <stdlib.h>

struct Checkpoint {
  cpthread_mutex_t mutex;
  cpthread_cond_t cond;
  prebroadcast_func_t prebroadcast_func;
  int count;
  int num_threads;
};

Checkpoint *checkpoint_create(int num_threads,
                              prebroadcast_func_t prebroadcast_func) {
  Checkpoint *checkpoint = malloc_or_die(sizeof(Checkpoint));
  checkpoint->count = 0;
  checkpoint->num_threads = num_threads;
  checkpoint->prebroadcast_func = prebroadcast_func;
  cpthread_mutex_init(&checkpoint->mutex);
  cpthread_cond_init(&checkpoint->cond);
  return checkpoint;
}

void checkpoint_destroy(Checkpoint *checkpoint) { free(checkpoint); }

void checkpoint_wait_parked(Checkpoint *checkpoint, void *data,
                            ThreadControl *thread_control) {
  cpthread_mutex_lock(&checkpoint->mutex);
  checkpoint->count++;

  if (checkpoint->count == checkpoint->num_threads) {
    checkpoint->prebroadcast_func(data);
    checkpoint->count = 0;
    cpthread_cond_broadcast(&checkpoint->cond);
  } else {
    thread_control_park(thread_control);
    cpthread_cond_wait(&checkpoint->cond, &checkpoint->mutex);
    thread_control_unpark(thread_control);
  }
  cpthread_mutex_unlock(&checkpoint->mutex);
}

void checkpoint_wait(Checkpoint *checkpoint, void *data) {
  checkpoint_wait_parked(checkpoint, data, NULL);
}