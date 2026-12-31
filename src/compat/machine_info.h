#ifndef COMPAT_MACHINE_INFO_H
#define COMPAT_MACHINE_INFO_H

// What this computer is, for a server that shows what a bot runs on. Nothing
// here tells one computer from another of its kind, or whose it is: no host
// name, no user, no serial number, no address.

#include <stddef.h>

enum {
  // Enough for every processor and system name, with its terminating null.
  MACHINE_INFO_TEXT_SIZE = 96,
};

// The processor's name as the system gives it ("Apple M2 Pro"), or its
// architecture when it has none. Never empty.
void machine_info_get_cpu(char *dest, size_t dest_size);

// The operating system and its version ("macOS 15.1", "Linux 6.8.0").
void machine_info_get_os(char *dest, size_t dest_size);

#endif
