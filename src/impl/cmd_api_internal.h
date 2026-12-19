#ifndef CMD_API_INTERNAL_H
#define CMD_API_INTERNAL_H

// For the engine's own wrappers over the Magpie handle (engine_dispatch.c),
// which read results the string API only prints. Not part of the library's
// exported API.

#include "../def/cmd_api_defs.h"
#include "config.h"

// The handle's configuration, or NULL if creation failed. Read it only while
// no async command runs, or through the locks its results provide.
Config *cmd_api_get_config(const Magpie *mp);

#endif
