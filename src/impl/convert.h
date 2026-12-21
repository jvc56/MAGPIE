#ifndef CONVERT_H
#define CONVERT_H

#include "../def/convert_defs.h"
#include "../ent/conversion_results.h"
#include "../ent/letter_distribution.h"
#include "../util/io_util.h"

typedef struct ConversionArgs {
  const char *conversion_type_string;
  const char *data_paths;
  const char *input_and_output_name;
  const char *ld_name;
  // The XS conversions' third and fourth arguments (see xs_convert), passed
  // as these two; NULL for every other conversion.
  const char *klv_name;
  const char *wmp_name;
  int num_threads;
} ConversionArgs;

void convert(const ConversionArgs *args, ConversionResults *conversion_results,
             ErrorStack *error_stack);
#endif