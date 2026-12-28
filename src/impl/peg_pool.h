#ifndef PEG_POOL_H
#define PEG_POOL_H

#include "../ent/thread_control.h"

// ---------------------------------------------------------------------------
// Work-stealing thread pool
// ---------------------------------------------------------------------------
//
// Persistent N-worker thread pool used by the pre-endgame solver to
// dispatch (cand × scenario) leaves, opp-perception inner work, and any
// other batched parallel jobs. Callers submit a batch of items and block
// until all complete; while blocked, the calling thread helps drain the
// queue so deeply nested submissions don't deadlock.
//
// Workers handle re-entry via help-while-waiting: a worker that submits a
// batch and waits for completion drains the shared queue while waiting, so
// nested submissions don't deadlock as long as queue items make forward
// progress without waiting on the same worker.
typedef struct PegPool PegPool;
typedef struct PegPoolBatch PegPoolBatch;

// Generic work-item signature. `worker_idx` is the pool's thread index used
// for cache keying (movegen / endgame caches keyed by this number).
typedef void (*PegPoolFn)(void *arg, int worker_idx);

// Create a pool with `num_workers` persistent worker threads. Movegen and
// endgame caches keyed by thread index will use indices in
// [thread_index_offset, thread_index_offset + num_workers).
// Its workers, and the threads that wait on its batches, report to
// `thread_control` (NULL for none) so a pause can tell when they all stop
// (see thread_control_park).
PegPool *peg_pool_create(int num_workers, int thread_index_offset,
                         ThreadControl *thread_control);

// Drain in-flight work, join workers, free. It is an error to destroy a
// pool while a submit_and_wait is still running on it.
void peg_pool_destroy(PegPool *pool);

// Number of workers / thread_index_offset queried back so external callers
// can pick a non-colliding helper_worker_idx and per-thread scratch sizes.
int peg_pool_num_workers(const PegPool *pool);
int peg_pool_thread_index_offset(const PegPool *pool);

// Current number of items queued (snapshot, taken under the queue mutex). Lets
// a caller gauge spare capacity: if below num_workers, workers are about to
// starve, so spawning more parallel sub-work is worthwhile (otherwise it's
// just redundant work contending for already-busy cores).
int peg_pool_queue_count(PegPool *pool);

// Snapshot of how many workers are currently blocked waiting for work (idle
// cores). Lets a caller decide when to lend spare cores to other work — e.g.
// inject an additional ABDADA worker into a long-running endgame solve. The
// value is a racy snapshot (workers come and go), which is fine for a
// scheduling heuristic.
int peg_pool_idle_workers(PegPool *pool);

// Snapshot of the cores doing nothing: the idle workers, and the threads asleep
// until the rest of a batch they submitted finishes. Those take no queued work,
// so this is for work that brings its own thread, e.g. an injected ABDADA
// worker. Racy, like peg_pool_idle_workers.
int peg_pool_spare_cores(PegPool *pool);

// Override the no-progress watchdog budget (seconds); 0 disables it. Use when
// the pool runs legitimately long tasks (e.g. deep endgame solves) that would
// otherwise trip the watchdog despite making progress.
void peg_pool_set_stuck_timeout_seconds(PegPool *pool, int seconds);

// Submit a batch of `n` items as `(fn, args[i])` pairs and block until all
// complete. While blocked, the calling thread helps drain queue items so
// nested submissions don't deadlock. `helper_worker_idx` is the index used
// for cache keying when the helper runs items; pass the calling worker's
// idx if invoked from inside a worker, otherwise any idx outside the
// pool's [offset, offset + num_workers) range. A NULL `pool` runs the batch
// inline on the calling thread (so callers can treat "no pool" as "run
// inline" without a separate code path).
void peg_pool_submit_and_wait(PegPool *pool, PegPoolFn fn, void *const *args,
                              int n, int helper_worker_idx);

// Like peg_pool_submit_and_wait, but for a batch whose items are re-entrant
// safe (they work on the per-worker nest-frame stack, not the fixed scratch
// games). The calling thread is assumed to itself be executing a job, so while
// it blocks it only help-drains other re-entrant items — never an outer job
// that would corrupt the in-progress one. Use for inner-peg scenario fan-out
// submitted from within an outer leaf evaluation.
void peg_pool_submit_and_wait_reentrant(PegPool *pool, PegPoolFn fn,
                                        void *const *args, int n,
                                        int helper_worker_idx);

// Queues a batch like peg_pool_submit_and_wait, without waiting for it, so a
// caller can queue what comes next while it runs. Every batch queued this way
// must be waited for with peg_pool_wait, which frees it. The pool must not be
// NULL, and the batch's items run as peg_pool_submit_and_wait's do.
// peg_pool_wait helps with the batch's own queued items only, then sleeps
// until they finish, and returns as soon as they have: never in the middle of
// another batch's item.
PegPoolBatch *peg_pool_submit(PegPool *pool, PegPoolFn fn, void *const *args,
                              int n);
void peg_pool_wait(PegPool *pool, PegPoolBatch *batch, int helper_worker_idx);

#endif
