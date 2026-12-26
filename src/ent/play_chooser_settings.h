#ifndef PLAY_CHOOSER_SETTINGS_H
#define PLAY_CHOOSER_SETTINGS_H

#include "../def/play_chooser_setting_defs.h"
#include <stdbool.h>

// The value of a switch. Auto is zero, so zeroed settings are all auto.
typedef enum {
  PLAY_CHOOSER_SWITCH_AUTO,
  PLAY_CHOOSER_SWITCH_TRUE,
  PLAY_CHOOSER_SWITCH_FALSE,
} play_chooser_switch_t;

// What a player set of PlayChooser's own settings: a play_chooser_switch_t for
// a switch, and for a number the number itself, or zero for auto.
typedef struct PlayChooserSettings {
  double values[NUMBER_OF_PLAY_CHOOSER_SETTINGS];
} PlayChooserSettings;

static inline bool
play_chooser_settings_is_auto(const PlayChooserSettings *settings,
                              play_chooser_setting_t setting) {
  return settings->values[setting] == 0.0;
}

// The switch's value, which is what auto chose if it is auto.
static inline bool
play_chooser_settings_get_switch(const PlayChooserSettings *settings,
                                 play_chooser_setting_t setting,
                                 bool auto_value) {
  if (play_chooser_settings_is_auto(settings, setting)) {
    return auto_value;
  }
  return (int)settings->values[setting] == PLAY_CHOOSER_SWITCH_TRUE;
}

// The whole number, or zero for auto.
static inline int
play_chooser_settings_get_int(const PlayChooserSettings *settings,
                              play_chooser_setting_t setting) {
  return (int)settings->values[setting];
}

#endif
