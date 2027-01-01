#include "cube_style.h"

#include "../util/io_util.h"
#include "../util/string_util.h"
#include "cube_match_strategy.h"
#include "cube_strategy.h"
#include <stdbool.h>
#include <stdlib.h>

enum {
  CUBE_STYLE_MAX_PERCENT = 100,
  CUBE_STYLE_POINTS_SEPARATOR = '/',
  CUBE_STYLE_LIST_SEPARATOR = ',',
};

bool cube_style_uses_match(const CubeStyle *style) {
  return style->type == CUBE_STYLE_MIXED ||
         style->type == CUBE_STYLE_NEVER_DOUBLES;
}

double cube_style_get_double_probability(const CubeStyle *style,
                                         const bool is_redouble,
                                         const CubeMatchDouble *match_double,
                                         const CubeChances *chances) {
  if (style->type == CUBE_STYLE_NEVER_DOUBLES) {
    return 0.0;
  }
  const bool uses_match = match_double != NULL && cube_style_uses_match(style);
  // Where a higher stake changes nothing for one of the players, even a known
  // result doesn't matter.
  if (uses_match && match_double->type != CUBE_MATCH_DOUBLE_BY_CHANCE) {
    return match_double->type == CUBE_MATCH_DOUBLE_ALWAYS ? 1.0 : 0.0;
  }
  if (chances->bag_letters == 0) {
    return chances->doubler_win_chance == 1.0 ? 1.0 : 0.0;
  }
  if (style->type == CUBE_STYLE_FIXED_POINTS) {
    return CUBE_STYLE_MAX_PERCENT * chances->doubler_win_chance >=
                   style->double_from
               ? 1.0
               : 0.0;
  }
  if (uses_match) {
    return cube_match_double_get_double_probability(
        match_double, chances->public_win_chance, chances->doubler_win_chance);
  }
  return cube_strategy_get_double_probability(is_redouble, chances->bag_letters,
                                              chances->public_win_chance,
                                              chances->doubler_win_chance);
}

double cube_style_get_accept_probability(const CubeStyle *style,
                                         const bool is_redouble,
                                         const CubeMatchDouble *match_double,
                                         const CubeChances *chances) {
  if (chances->bag_letters == 0) {
    return chances->answerer_win_chance == 1.0 ? 0.0 : 1.0;
  }
  if (style->type == CUBE_STYLE_FIXED_POINTS) {
    return CUBE_STYLE_MAX_PERCENT * chances->answerer_win_chance <=
                   style->accept_to
               ? 1.0
               : 0.0;
  }
  if (match_double != NULL && cube_style_uses_match(style)) {
    return cube_match_double_get_accept_probability(
        match_double, chances->public_win_chance, chances->answerer_win_chance);
  }
  return cube_strategy_get_accept_probability(is_redouble, chances->bag_letters,
                                              chances->public_win_chance,
                                              chances->answerer_win_chance);
}

bool cube_styles_are_equal(const CubeStyle *style1, const CubeStyle *style2) {
  return style1->type == style2->type &&
         style1->double_from == style2->double_from &&
         style1->accept_to == style2->accept_to;
}

// Whether style_str is two percentages, which it then loads.
static bool cube_style_load_points(const char *style_str, CubeStyle *style) {
  StringSplitter *points =
      split_string(style_str, CUBE_STYLE_POINTS_SEPARATOR, false);
  bool is_valid = string_splitter_get_number_of_items(points) == 2;
  int percents[2] = {0, 0};
  for (int point_idx = 0; is_valid && point_idx < 2; point_idx++) {
    const char *percent_str = string_splitter_get_item(points, point_idx);
    ErrorStack *error_stack = error_stack_create();
    is_valid = is_all_digits_or_empty(percent_str) &&
               !is_string_empty_or_null(percent_str);
    if (is_valid) {
      percents[point_idx] = string_to_int(percent_str, error_stack);
      is_valid = error_stack_is_empty(error_stack) &&
                 percents[point_idx] <= CUBE_STYLE_MAX_PERCENT;
    }
    error_stack_destroy(error_stack);
  }
  string_splitter_destroy(points);
  if (is_valid) {
    *style = (CubeStyle){.type = CUBE_STYLE_FIXED_POINTS,
                         .double_from = percents[0],
                         .accept_to = percents[1]};
  }
  return is_valid;
}

void cube_style_load(const char *style_str, CubeStyle *style,
                     ErrorStack *error_stack) {
  if (!is_string_empty_or_null(style_str)) {
    if (has_iprefix(style_str, CUBE_STYLE_NEVER_DOUBLES_STRING)) {
      *style = (CubeStyle){.type = CUBE_STYLE_NEVER_DOUBLES};
      return;
    }
    if (has_iprefix(style_str, CUBE_STYLE_MIXED_STRING)) {
      *style = (CubeStyle){.type = CUBE_STYLE_MIXED};
      return;
    }
    if (has_iprefix(style_str, CUBE_STYLE_IGNORES_MATCH_STRING)) {
      *style = (CubeStyle){.type = CUBE_STYLE_IGNORES_MATCH};
      return;
    }
    if (cube_style_load_points(style_str, style)) {
      return;
    }
  }
  error_stack_push(
      error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_CUBE_PLAYER,
      get_formatted_string(
          "unrecognized cube player '%s'; it must be '" CUBE_STYLE_MIXED_STRING
          "', '" CUBE_STYLE_NEVER_DOUBLES_STRING
          "', '" CUBE_STYLE_IGNORES_MATCH_STRING
          "' or two percentages from 0 to 100, such as 70%c78 to double from "
          "70%% and decline above 78%%",
          style_str == NULL ? "" : style_str, CUBE_STYLE_POINTS_SEPARATOR));
}

void string_builder_add_cube_style(StringBuilder *sb, const CubeStyle *style) {
  switch (style->type) {
  case CUBE_STYLE_MIXED:
    string_builder_add_string(sb, CUBE_STYLE_MIXED_STRING);
    break;
  case CUBE_STYLE_NEVER_DOUBLES:
    string_builder_add_string(sb, CUBE_STYLE_NEVER_DOUBLES_STRING);
    break;
  case CUBE_STYLE_IGNORES_MATCH:
    string_builder_add_string(sb, CUBE_STYLE_IGNORES_MATCH_STRING);
    break;
  case CUBE_STYLE_FIXED_POINTS:
    string_builder_add_formatted_string(sb, "%d%c%d", style->double_from,
                                        CUBE_STYLE_POINTS_SEPARATOR,
                                        style->accept_to);
    break;
  }
}

void cube_style_list_load(const char *styles_str, CubeStyleList *style_list,
                          ErrorStack *error_stack) {
  StringSplitter *style_strs =
      split_string(styles_str, CUBE_STYLE_LIST_SEPARATOR, false);
  const int num_styles = string_splitter_get_number_of_items(style_strs);
  CubeStyleList new_list = {.num_styles = 0};
  if (num_styles > CUBE_STYLE_LIST_CAPACITY) {
    error_stack_push(
        error_stack, ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_CUBE_PLAYER,
        get_formatted_string("at most %d cube players can be compared, but got "
                             "%d",
                             CUBE_STYLE_LIST_CAPACITY, num_styles));
  }
  for (int style_idx = 0;
       error_stack_is_empty(error_stack) && style_idx < num_styles;
       style_idx++) {
    const char *style_str = string_splitter_get_item(style_strs, style_idx);
    CubeStyle style = {.type = CUBE_STYLE_MIXED};
    cube_style_load(style_str, &style, error_stack);
    for (int other_idx = 0;
         error_stack_is_empty(error_stack) && other_idx < style_idx;
         other_idx++) {
      if (cube_styles_are_equal(&new_list.styles[other_idx], &style)) {
        error_stack_push(error_stack,
                         ERROR_STATUS_CONFIG_LOAD_UNRECOGNIZED_CUBE_PLAYER,
                         get_formatted_string(
                             "cube player '%s' is listed twice", style_str));
      }
    }
    new_list.styles[style_idx] = style;
    new_list.num_styles++;
  }
  string_splitter_destroy(style_strs);
  if (error_stack_is_empty(error_stack)) {
    *style_list = new_list;
  }
}

void string_builder_add_cube_style_list(StringBuilder *sb,
                                        const CubeStyleList *style_list) {
  for (int style_idx = 0; style_idx < style_list->num_styles; style_idx++) {
    if (style_idx > 0) {
      string_builder_add_char(sb, CUBE_STYLE_LIST_SEPARATOR);
    }
    string_builder_add_cube_style(sb, &style_list->styles[style_idx]);
  }
}
