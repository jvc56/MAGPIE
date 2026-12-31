#include "machine_info.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#if defined(__EMSCRIPTEN__)
#elif defined(_WIN32) || defined(_WIN64)
#include <windows.h>
#elif defined(__APPLE__) || defined(__MACH__)
#include <sys/sysctl.h>
#include <sys/utsname.h>
#else
#include <sys/utsname.h>
#endif

// Copies text without the blanks around it, and with one for each run of
// blanks or control characters inside it: processor names are padded.
static void copy_tidied(char *dest, size_t dest_size, const char *text) {
  size_t length = 0;
  bool blank_due = false;
  for (const char *at = text; *at != '\0' && length + 2 < dest_size; at++) {
    if ((unsigned char)*at <= ' ') {
      blank_due = length > 0;
      continue;
    }
    if (blank_due) {
      dest[length++] = ' ';
      blank_due = false;
    }
    dest[length++] = *at;
  }
  dest[length] = '\0';
}

#if defined(__EMSCRIPTEN__)

void machine_info_get_cpu(char *dest, size_t dest_size) {
  copy_tidied(dest, dest_size, "wasm");
}

void machine_info_get_os(char *dest, size_t dest_size) {
  copy_tidied(dest, dest_size, "browser");
}

#elif defined(_WIN32) || defined(_WIN64)

static bool read_registry_text(const char *key, const char *name, char *dest,
                               DWORD dest_size) {
  return RegGetValueA(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ, NULL, dest,
                      &dest_size) == ERROR_SUCCESS;
}

void machine_info_get_cpu(char *dest, size_t dest_size) {
  char name[MACHINE_INFO_TEXT_SIZE * 2];
  const bool found = read_registry_text(
      "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
      "ProcessorNameString", name, (DWORD)sizeof(name));
  copy_tidied(dest, dest_size, found ? name : "unknown");
}

void machine_info_get_os(char *dest, size_t dest_size) {
  char build[32];
  const bool found = read_registry_text(
      "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "CurrentBuildNumber",
      build, (DWORD)sizeof(build));
  char text[MACHINE_INFO_TEXT_SIZE];
  (void)snprintf(text, sizeof(text), "Windows%s%s", found ? " build " : "",
                 found ? build : "");
  copy_tidied(dest, dest_size, text);
}

#else

static void copy_architecture(char *dest, size_t dest_size) {
  struct utsname names;
  copy_tidied(dest, dest_size, uname(&names) == 0 ? names.machine : "unknown");
}

#if defined(__APPLE__) || defined(__MACH__)

static bool read_sysctl_text(const char *name, char *dest, size_t dest_size) {
  size_t length = dest_size - 1;
  if (sysctlbyname(name, dest, &length, NULL, 0) != 0) {
    return false;
  }
  dest[length] = '\0';
  return dest[0] != '\0';
}

void machine_info_get_cpu(char *dest, size_t dest_size) {
  char name[MACHINE_INFO_TEXT_SIZE * 2];
  if (read_sysctl_text("machdep.cpu.brand_string", name, sizeof(name))) {
    copy_tidied(dest, dest_size, name);
  } else {
    copy_architecture(dest, dest_size);
  }
}

void machine_info_get_os(char *dest, size_t dest_size) {
  char version[32];
  const bool found =
      read_sysctl_text("kern.osproductversion", version, sizeof(version));
  char text[MACHINE_INFO_TEXT_SIZE];
  (void)snprintf(text, sizeof(text), "macOS %s", found ? version : "");
  copy_tidied(dest, dest_size, text);
}

#else

void machine_info_get_cpu(char *dest, size_t dest_size) {
  dest[0] = '\0';
  FILE *stream = fopen("/proc/cpuinfo", "r");
  if (stream) {
    char line[512];
    while (dest[0] == '\0' && fgets(line, sizeof(line), stream)) {
      const char *colon = strchr(line, ':');
      if (colon && strncmp(line, "model name", strlen("model name")) == 0) {
        copy_tidied(dest, dest_size, colon + 1);
      }
    }
    (void)fclose(stream);
  }
  // An ARM system lists no model names.
  if (dest[0] == '\0') {
    copy_architecture(dest, dest_size);
  }
}

void machine_info_get_os(char *dest, size_t dest_size) {
  struct utsname names;
  if (uname(&names) != 0) {
    copy_tidied(dest, dest_size, "unknown");
    return;
  }
  // "6.8.0-45-generic": the build after the version says nothing here.
  names.release[strcspn(names.release, "-+")] = '\0';
  char text[sizeof(names.sysname) + sizeof(names.release) + 1];
  (void)snprintf(text, sizeof(text), "%s %s", names.sysname, names.release);
  copy_tidied(dest, dest_size, text);
}

#endif
#endif
