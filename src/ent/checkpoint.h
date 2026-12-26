#ifndef CHECKPOINT_H
#define CHECKPOINT_H

#include "thread_control.h"

typedef struct Checkpoint Checkpoint;

typedef void (*prebroadcast_func_t)(void *);

Checkpoint *checkpoint_create(int num_threads,
                              prebroadcast_func_t prebroadcast_func);
void checkpoint_destroy(Checkpoint *checkpoint);
void checkpoint_wait(Checkpoint *checkpoint, void *data);
// The same, parking a waiting thread on `thread_control` (see
// thread_control_park); the last to arrive runs and is not parked.
void checkpoint_wait_parked(Checkpoint *checkpoint, void *data,
                            ThreadControl *thread_control);

#endif
