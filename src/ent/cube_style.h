#ifndef CUBE_STYLE_H
#define CUBE_STYLE_H

#include "../util/io_util.h"
#include "../util/string_util.h"
#include "cube_match_strategy.h"
#include <stdbool.h>

// How a computer player plays the doubling cube (see cube.h): how often it
// doubles, and how often it accepts, given the doubler's chance of winning.

typedef enum {
  // The strategy of cube_strategy.h, which decides partly by chance. In a match
  // it goes by the score too (see cube_match_strategy.h).
  CUBE_STYLE_MIXED,
  // Never doubles, and accepts as above: to measure what doubling is worth.
  CUBE_STYLE_NEVER_DOUBLES,
  // As the first, but plays for points whatever the score of the match: to
  // measure what going by the score is worth.
  CUBE_STYLE_IGNORES_MATCH,
  // Doubles from one chance of winning, and declines above another. It never
  // decides by chance, so it gives its rack away. It ignores a match's score.
  CUBE_STYLE_FIXED_POINTS,
} cube_style_type_t;

#define CUBE_STYLE_MIXED_STRING "mixed"
#define CUBE_STYLE_NEVER_DOUBLES_STRING "never"
#define CUBE_STYLE_IGNORES_MATCH_STRING "points"

typedef struct CubeStyle {
  cube_style_type_t type;
  // For CUBE_STYLE_FIXED_POINTS, in percent: the lowest chance of winning it
  // doubles with, and the doubler's highest that it accepts. Otherwise 0.
  int double_from;
  int accept_to;
} CubeStyle;

// What a decision about the cube goes by.
typedef struct CubeChances {
  // The tiles in the bag. With none left the players know each other's racks,
  // and the chances below are the result, a tie being a half.
  int bag_letters;
  // The doubler's chance of winning, from 0 to 1, as everyone knows it, as the
  // doubler does, and as the opponent who answers does.
  double public_win_chance;
  double doubler_win_chance;
  double answerer_win_chance;
} CubeChances;

// How often the style doubles, and how often it accepts, from 0 to 1.
// is_redouble: the doubler holds the cube, which is otherwise in the middle.
// match_double is what a match's score says of the double, or NULL without a
// match.
double cube_style_get_double_probability(const CubeStyle *style,
                                         bool is_redouble,
                                         const CubeMatchDouble *match_double,
                                         const CubeChances *chances);
double cube_style_get_accept_probability(const CubeStyle *style,
                                         bool is_redouble,
                                         const CubeMatchDouble *match_double,
                                         const CubeChances *chances);
// Whether the style goes by the score of a match.
bool cube_style_uses_match(const CubeStyle *style);

bool cube_styles_are_equal(const CubeStyle *style1, const CubeStyle *style2);
// Reads "mixed", "never", "points" (or the start of one) or the two percentages
// of CUBE_STYLE_FIXED_POINTS, as in "70/78".
void cube_style_load(const char *style_str, CubeStyle *style,
                     ErrorStack *error_stack);
void string_builder_add_cube_style(StringBuilder *sb, const CubeStyle *style);

// The most styles compared at once.
enum { CUBE_STYLE_LIST_CAPACITY = 8 };

typedef struct CubeStyleList {
  CubeStyle styles[CUBE_STYLE_LIST_CAPACITY];
  int num_styles;
} CubeStyleList;

// Reads styles separated by commas, all of them different. The list is
// unchanged after an error.
void cube_style_list_load(const char *styles_str, CubeStyleList *style_list,
                          ErrorStack *error_stack);
void string_builder_add_cube_style_list(StringBuilder *sb,
                                        const CubeStyleList *style_list);

#endif
