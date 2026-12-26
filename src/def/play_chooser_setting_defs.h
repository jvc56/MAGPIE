#ifndef PLAY_CHOOSER_SETTING_DEFS_H
#define PLAY_CHOOSER_SETTING_DEFS_H

// PlayChooser's own settings. Each one takes auto, the default, which leaves
// the choice to PlayChooser, and otherwise true or false (a switch) or a number
// from its range. An option for both players and one for each player set it:
// -pcrlamc, -pcrlamc1 and -pcrlamc2.
//
// Every row is X(token, option name, kind, least, most).
#define PLAY_CHOOSER_SETTINGS(X)                                               \
  X(PC_RLAMC, "pcrlamc", SWITCH, 0, 0)                                         \
  X(PC_LAMC, "pclamc", SWITCH, 0, 0)                                           \
  X(PC_LAMC_SHARE, "pclamcshare", DOUBLE, 0.01, 0.6)                           \
  X(PC_INFER, "pcinfer", SWITCH, 0, 0)                                         \
  X(PC_STEER, "pcsteer", SWITCH, 0, 0)                                         \
  X(PC_BELIEF, "pcbelief", SWITCH, 0, 0)                                       \
  X(PC_CENSUS, "pccensus", SWITCH, 0, 0)                                       \
  X(PC_BOOK, "pcbook", SWITCH, 0, 0)                                           \
  X(PC_PLAYS, "pcplays", INT, 1, 100000)                                       \
  X(PC_PLIES, "pcplies", INT, 1, 25)                                           \
  X(PC_MIN_ROLLOUTS, "pcminrollouts", INT, 1, 1000000000)                      \
  X(PC_SAVE, "pcsave", SWITCH, 0, 0)                                           \
  X(PC_STOP, "pcstop", SWITCH, 0, 0)                                           \
  X(PC_STOP_MARGIN, "pcstopmargin", DOUBLE, 0, 100)                            \
  X(PC_OVERRUN, "pcoverrun", SWITCH, 0, 0)                                     \
  X(PC_PEG, "pcpeg", SWITCH, 0, 0)                                             \
  X(PC_PEG_NESTED, "pcpegnested", SWITCH, 0, 0)                                \
  X(PC_PEG_FIRST_WIN, "pcpegfirstwin", SWITCH, 0, 0)                           \
  X(PC_PEG_PESS, "pcpegpess", SWITCH, 0, 0)                                    \
  X(PC_PEG_ALL, "pcpegall", SWITCH, 0, 0)                                      \
  X(PC_WIN_FIRST, "pcwinfirst", SWITCH, 0, 0)                                  \
  X(PC_ENDGAME_PLIES, "pceplies", INT, 1, 25)                                  \
  X(PC_BAG_CYCLE, "pcbagcycle", SWITCH, 0, 0)                                  \
  X(PC_FINISH, "pcfinish", SWITCH, 0, 0)

typedef enum {
  PLAY_CHOOSER_SETTING_KIND_SWITCH,
  PLAY_CHOOSER_SETTING_KIND_INT,
  PLAY_CHOOSER_SETTING_KIND_DOUBLE,
} play_chooser_setting_kind_t;

#define PLAY_CHOOSER_SETTING_ENUM(token, name, kind, least, most)              \
  PLAY_CHOOSER_SETTING_##token,
typedef enum {
  PLAY_CHOOSER_SETTINGS(PLAY_CHOOSER_SETTING_ENUM)
  // This must always be last for the count to be accurate.
  NUMBER_OF_PLAY_CHOOSER_SETTINGS,
} play_chooser_setting_t;
#undef PLAY_CHOOSER_SETTING_ENUM

#endif
