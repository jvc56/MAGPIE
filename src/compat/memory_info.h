#ifndef COMPAT_MEMORY_INFO_H
#define COMPAT_MEMORY_INFO_H

#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

#include "../util/io_util.h"

// Platform-specific includes
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#elif defined(_WIN32) || defined(_WIN64)
#include <windows.h>
#elif defined(__APPLE__) || defined(__MACH__)
#include <mach/mach.h>
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#elif defined(__linux__) || defined(__unix__) || defined(__posix__)
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#endif

// Search budgets use a fixed base on browsers; linear-memory growth must not
// increase subsequent search allocations. Native budgets use physical RAM.
#ifdef __EMSCRIPTEN__
#define DEFAULT_TT_FRACTION 0.125
#define TT_MIN_SIZE_POWER 20
#define PEG_TT_MIN_SIZE_POWER 12
#else
#define DEFAULT_TT_FRACTION 0.25
#define TT_MIN_SIZE_POWER 24
#define PEG_TT_MIN_SIZE_POWER TT_MIN_SIZE_POWER
#endif

// Per-worker stack of the PEG pool (peg_pool.c). Workers recurse into nested
// solves while help-draining the queue (bounded by the PEG fork-nesting cap).
// Natively 64 MiB is virtual address space, committed lazily, so only the
// nesting depth actually reached is paid for. Emscripten instead mallocs each
// thread's whole stack from the wasm heap the searches and lexica share, so the
// browser gets a stack sized to use: a native worker stack reaches about 20 KiB
// at the default nesting depth, and the PEG suite plus nesting four deep on
// four workers run within 256 KiB in wasm with STACK_OVERFLOW_CHECK.
#ifdef __EMSCRIPTEN__
enum {
  PEG_POOL_WORKER_STACK_BYTES = 4 * 1024 * 1024,
};
#else
enum {
  PEG_POOL_WORKER_STACK_BYTES = 64 * 1024 * 1024,
};
#endif

// Stack of the thread a cmd_api async command runs on. Natively, a secondary
// thread's default stack is small (512 KB on macOS, 1 MB on Windows), so the
// engine's async commands get the 8 MB a command line's main thread has, as
// virtual address space committed lazily. Emscripten mallocs a thread's whole
// stack from the wasm heap, so the browser keeps its default (0 asks for it).
#ifdef __EMSCRIPTEN__
enum {
  CMD_API_ASYNC_STACK_BYTES = 0,
};
#else
enum {
  CMD_API_ASYNC_STACK_BYTES = 8 * 1024 * 1024,
};
#endif

// Buckets of a simulation's best-move carry (best_move_carry.h), about 12 KB
// each, nearly all of it lane bounds: about 12 MB natively. The browser's
// simulations share the wasm heap with the lexica, so there the carry takes
// about 1.5 MB; 128 buckets of 8 bounds a lane still skip more lanes than
// 1024 buckets of 2.
#ifdef __EMSCRIPTEN__
enum {
  SIM_BEST_MOVE_CARRY_BUCKETS = 128,
};
#else
enum {
  SIM_BEST_MOVE_CARRY_BUCKETS = 1024,
};
#endif

// Entries of an endgame worker's lane shadow cache (lane_shadow_cache.h), as
// a power of two: natively 2^16 entries of 64 bytes, 4 MiB a worker. The
// browser's endgames share the wasm heap with the lexica and the
// transposition table, so there it is 2^12, 256 KiB a worker.
#ifdef __EMSCRIPTEN__
enum {
  ENDGAME_LANE_SHADOW_CACHE_INDEX_BITS = 12,
};
#else
enum {
  ENDGAME_LANE_SHADOW_CACHE_INDEX_BITS = 16,
};
#endif

// Entries of the anchor plays an endgame worker's lane shadow cache holds, as
// a power of two: natively 2^18 entries of 32 bytes, 8 MiB a worker; in the
// browser 2^13, 256 KiB a worker.
#ifdef __EMSCRIPTEN__
enum {
  ENDGAME_ANCHOR_PLAY_CACHE_INDEX_BITS = 13,
};
#else
enum {
  ENDGAME_ANCHOR_PLAY_CACHE_INDEX_BITS = 18,
};
#endif

// Entries of the cross set cache (cross_set_cache.h) of an endgame worker, a
// simulation worker or an autoplay game, as a power of two: natively 2^14
// entries of 64 bytes, 1 MiB each, which answers about 99% of an endgame's or
// a simulation's cross sets. In the browser 2^11, 128 KiB each.
#ifdef __EMSCRIPTEN__
enum {
  CROSS_SET_CACHE_INDEX_BITS = 11,
};
#else
enum {
  CROSS_SET_CACHE_INDEX_BITS = 14,
};
#endif

static inline bool search_memory_is_bounded(void) {
#ifdef __EMSCRIPTEN__
  return true;
#else
  return false;
#endif
}

static inline uint64_t get_search_memory_budget_base(void) {
  uint64_t total_memory = 0;

#if defined(__EMSCRIPTEN__)
  // Fixed browser budgeting base: growing the heap for data must not also
  // grow search tables on the next solve. 0.125 reserves a stable 32 MiB TT.
  total_memory = 256ULL * 1024 * 1024;

#elif defined(_WIN32) || defined(_WIN64)
  // Windows implementation
  MEMORYSTATUSEX statex;
  statex.dwLength = sizeof(statex);
  if (GlobalMemoryStatusEx(&statex)) {
    total_memory = statex.ullTotalPhys;
  } else {
    log_fatal("error retrieving memory info on Windows");
  }

#elif defined(__APPLE__) || defined(__MACH__)
  // macOS implementation
  int64_t memsize;
  size_t len = sizeof(memsize);
  if (sysctlbyname("hw.memsize", &memsize, &len, NULL, 0) == 0) {
    total_memory = memsize;
  } else {
    perror("sysctlbyname failed");
  }

#elif defined(__linux__)
  // Linux implementation
  FILE *file = fopen_or_die("/proc/meminfo", "r");
  if (!file) {
    perror("Unable to open /proc/meminfo");
    return 0;
  }

  char line[256];
  while (fgets(line, sizeof(line), file)) {
    if (strncmp(line, "MemTotal:", 9) == 0) {
      char *endptr;
      errno = 0;
      unsigned long memtotal_kb = strtoul(line + 9, &endptr, 10);

      // Check for conversion errors
      if (errno != 0 || endptr == line + 9) {
        log_fatal("error parsing memtotal");
      }

      // Skip whitespace after the number
      while (*endptr == ' ' || *endptr == '\t') {
        endptr++;
      }

      // Verify we found "kB" (case insensitive check)
      if (strncasecmp(endptr, "kB", 2) != 0) {
        log_fatal("expected 'kB' unit in meminfo");
      }

      total_memory = memtotal_kb * 1024; // Convert from KB to Bytes
      break;
    }
  }
  fclose_or_die(file);
#else
  log_fatal("unsupported platform");
#endif

  return total_memory;
}

// The memory a new allocation can have without the system swapping, in
// *available_bytes: MemAvailable on Linux, the available physical memory on
// Windows, the free, inactive and purgeable pages on macOS. False where it
// cannot be found (browsers), which a caller takes as unconstrained.
static inline bool get_available_memory_bytes(int64_t *available_bytes) {
#if defined(__EMSCRIPTEN__)
  (void)available_bytes;
  return false;
#elif defined(_WIN32) || defined(_WIN64)
  MEMORYSTATUSEX statex;
  statex.dwLength = sizeof(statex);
  if (!GlobalMemoryStatusEx(&statex)) {
    return false;
  }
  *available_bytes = statex.ullAvailPhys > (DWORDLONG)INT64_MAX
                         ? INT64_MAX
                         : (int64_t)statex.ullAvailPhys;
  return true;
#elif defined(__APPLE__) || defined(__MACH__)
  // Inactive and purgeable pages are reclaimed for a new allocation before
  // anything is swapped out, so they count as available, as Activity Monitor
  // counts them.
  vm_statistics64_data_t stats = {0};
  mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
  if (host_statistics64(mach_host_self(), HOST_VM_INFO64,
                        (host_info64_t)&stats, &count) != KERN_SUCCESS) {
    return false;
  }
  vm_size_t page_size = 0;
  if (host_page_size(mach_host_self(), &page_size) != KERN_SUCCESS) {
    return false;
  }
  const uint64_t pages = (uint64_t)stats.free_count +
                         (uint64_t)stats.inactive_count +
                         (uint64_t)stats.purgeable_count;
  *available_bytes = pages > (uint64_t)INT64_MAX / (uint64_t)page_size
                         ? INT64_MAX
                         : (int64_t)(pages * (uint64_t)page_size);
  return true;
#elif defined(__linux__)
  FILE *file = fopen("/proc/meminfo", "r");
  if (!file) {
    return false;
  }
  bool found = false;
  char line[256];
  while (!found && fgets(line, sizeof(line), file)) {
    if (strncmp(line, "MemAvailable:", 13) == 0) {
      char *endptr;
      errno = 0;
      const unsigned long long kilobytes = strtoull(line + 13, &endptr, 10);
      found = errno == 0 && endptr != line + 13 &&
              kilobytes < (unsigned long long)INT64_MAX / 1024;
      if (found) {
        *available_bytes = (int64_t)(kilobytes * 1024);
      }
    }
  }
  (void)fclose(file);
  return found;
#else
  (void)available_bytes;
  return false;
#endif
}

static inline int get_num_cores(void) {
  int core_count = 1; // Default fallback value

#if defined(__EMSCRIPTEN__)
  // WASM/Emscripten: Use navigator.hardwareConcurrency via JS
  // For now, return a reasonable default
  core_count = EM_ASM_INT({
    return (typeof navigator !== 'undefined' && navigator.hardwareConcurrency)
           ? navigator.hardwareConcurrency
           : 4;
  });

#elif defined(_WIN32) || defined(_WIN64)
                      // === Implementation for Windows ===
  SYSTEM_INFO sys_info;
  GetSystemInfo(&sys_info);
  core_count = (int)sys_info.dwNumberOfProcessors;
  // The core_count will be at least 1, as GetSystemInfo will succeed.

#elif defined(__APPLE__) || defined(__MACH__)
                      // === Implementation for macOS (Darwin) ===
  int name[] = {CTL_HW, HW_NCPU};
  size_t size = sizeof(core_count);

  if (sysctl(name, 2, &core_count, &size, NULL, 0) == -1) {
    // sysctl failed, return default
    core_count = 1;
  }

#elif defined(__linux__) || defined(__unix__) || defined(__posix__)
                      // === Implementation for Linux and other POSIX-compatible
                      // systems ===
  long num_cores = sysconf(_SC_NPROCESSORS_ONLN);
  if (num_cores > 0) {
    core_count = (int)num_cores;
  }

#else
                      // If the OS is not recognized, a warning is printed and
                      // the default value (1) is used.
  fprintf(stderr, "Warning: Unknown operating system. Returning 1 core.\n");
  core_count = 1;

#endif

  return core_count;
}

#endif