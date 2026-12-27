#include "json.h"

#include "../compat/cjson.h"
#include "io_util.h"
#include "string_util.h"
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// JsonValue is cJSON behind an opaque name so the rest of MAGPIE never sees
// cJSON's types or conventions.
struct JsonValue;

static cJSON *as_cjson(const JsonValue *value) { return (cJSON *)value; }

static JsonValue *as_json(cJSON *value) { return (JsonValue *)value; }

JsonValue *json_parse(const char *text, ErrorStack *error_stack) {
  // The error position comes back here rather than from cJSON_GetErrorPtr,
  // a global that another thread's parse can change, and text after the
  // value is an error.
  const char *position = NULL;
  cJSON *parsed = cJSON_ParseWithOpts(text, &position, true);
  if (!parsed) {
    error_stack_push(
        error_stack, ERROR_STATUS_JSON_PARSE_FAILED,
        get_formatted_string("could not parse JSON near: %.60s",
                             position ? position : "(start of input)"));
    return NULL;
  }
  return as_json(parsed);
}

void json_destroy(const JsonValue *value) {
  if (value) {
    cJSON_Delete(as_cjson(value));
  }
}

const JsonValue *json_object_get(const JsonValue *object, const char *key) {
  if (!object) {
    return NULL;
  }
  return as_json(cJSON_GetObjectItemCaseSensitive(as_cjson(object), key));
}

bool json_is_null(const JsonValue *value) {
  return !value || cJSON_IsNull(as_cjson(value));
}

bool json_is_array(const JsonValue *value) {
  return value && cJSON_IsArray(as_cjson(value));
}

bool json_is_object(const JsonValue *value) {
  return value && cJSON_IsObject(as_cjson(value));
}

int json_object_size(const JsonValue *object) {
  if (!json_is_object(object)) {
    return 0;
  }
  return cJSON_GetArraySize(as_cjson(object));
}

const char *json_object_key_at(const JsonValue *object, int index) {
  if (!json_is_object(object)) {
    return NULL;
  }
  const cJSON *member = cJSON_GetArrayItem(as_cjson(object), index);
  return member ? member->string : NULL;
}

int json_array_length(const JsonValue *array) {
  if (!json_is_array(array)) {
    return 0;
  }
  return cJSON_GetArraySize(as_cjson(array));
}

const JsonValue *json_array_get(const JsonValue *array, int index) {
  if (!json_is_array(array)) {
    return NULL;
  }
  return as_json(cJSON_GetArrayItem(as_cjson(array), index));
}

const char *json_array_get_string(const JsonValue *array, int index) {
  const JsonValue *element = json_array_get(array, index);
  if (!element || !cJSON_IsString(as_cjson(element))) {
    return NULL;
  }
  return as_cjson(element)->valuestring;
}

const JsonValue *json_next(const JsonValue *value) {
  return value ? (const JsonValue *)as_cjson(value)->next : NULL;
}
bool json_number(const JsonValue *value, double *number) {
  if (!value || !cJSON_IsNumber(as_cjson(value))) {
    return false;
  }
  *number = as_cjson(value)->valuedouble;
  return true;
}

int64_t json_array_get_int_or(const JsonValue *array, int index,
                              int64_t fallback) {
  const JsonValue *element = json_array_get(array, index);
  if (!element || !cJSON_IsNumber(as_cjson(element))) {
    return fallback;
  }
  return (int64_t)as_cjson(element)->valuedouble;
}

static void push_missing(ErrorStack *error_stack, const char *key) {
  error_stack_push(error_stack, ERROR_STATUS_JSON_FIELD_MISSING,
                   get_formatted_string("JSON field '%s' is missing", key));
}

static void push_wrong_type(ErrorStack *error_stack, const char *key,
                            const char *expected) {
  error_stack_push(
      error_stack, ERROR_STATUS_JSON_FIELD_WRONG_TYPE,
      get_formatted_string("JSON field '%s' is not %s", key, expected));
}

const char *json_get_string(const JsonValue *object, const char *key,
                            ErrorStack *error_stack) {
  const JsonValue *field = json_object_get(object, key);
  if (!field) {
    push_missing(error_stack, key);
    return "";
  }
  if (!cJSON_IsString(as_cjson(field))) {
    push_wrong_type(error_stack, key, "a string");
    return "";
  }
  return as_cjson(field)->valuestring;
}

// A JSON number as an integer, truncated toward zero, and saturated at the
// int64 range: converting a double outside it is undefined. NaN, which JSON
// cannot carry, is 0.
static int64_t number_to_int64(double value) {
  if (value != value) {
    return 0;
  }
  // 2^63: INT64_MAX is not representable as a double.
  if (value >= 9223372036854775808.0) {
    return INT64_MAX;
  }
  if (value <= -9223372036854775808.0) {
    return INT64_MIN;
  }
  return (int64_t)value;
}

int64_t json_get_int(const JsonValue *object, const char *key,
                     ErrorStack *error_stack) {
  const JsonValue *field = json_object_get(object, key);
  if (!field) {
    push_missing(error_stack, key);
    return 0;
  }
  if (!cJSON_IsNumber(as_cjson(field))) {
    push_wrong_type(error_stack, key, "a number");
    return 0;
  }
  return number_to_int64(as_cjson(field)->valuedouble);
}

double json_get_double(const JsonValue *object, const char *key,
                       ErrorStack *error_stack) {
  const JsonValue *field = json_object_get(object, key);
  if (!field) {
    push_missing(error_stack, key);
    return 0.0;
  }
  if (!cJSON_IsNumber(as_cjson(field))) {
    push_wrong_type(error_stack, key, "a number");
    return 0.0;
  }
  return as_cjson(field)->valuedouble;
}

uint64_t json_get_uint64_string(const JsonValue *object, const char *key,
                                ErrorStack *error_stack) {
  const JsonValue *field = json_object_get(object, key);
  if (!field) {
    push_missing(error_stack, key);
    return 0;
  }
  if (!cJSON_IsString(as_cjson(field))) {
    push_wrong_type(error_stack, key, "a decimal string");
    return 0;
  }
  const char *text = as_cjson(field)->valuestring;
  char *end = NULL;
  const unsigned long long parsed = strtoull(text, &end, 10);
  if (end == text || (end && *end != '\0')) {
    error_stack_push(
        error_stack, ERROR_STATUS_JSON_FIELD_WRONG_TYPE,
        get_formatted_string("JSON field '%s' is not a decimal integer: %s",
                             key, text));
    return 0;
  }
  return (uint64_t)parsed;
}

bool json_get_bool_or(const JsonValue *object, const char *key, bool fallback) {
  const JsonValue *field = json_object_get(object, key);
  if (!field || !cJSON_IsBool(as_cjson(field))) {
    return fallback;
  }
  return cJSON_IsTrue(as_cjson(field));
}

int64_t json_get_int64_or(const JsonValue *object, const char *key,
                          int64_t fallback) {
  const JsonValue *field = json_object_get(object, key);
  if (!field || !cJSON_IsNumber(as_cjson(field))) {
    return fallback;
  }
  return number_to_int64(as_cjson(field)->valuedouble);
}

int json_get_int_or(const JsonValue *object, const char *key, int fallback) {
  const int64_t value = json_get_int64_or(object, key, fallback);
  if (value > INT_MAX) {
    return INT_MAX;
  }
  if (value < INT_MIN) {
    return INT_MIN;
  }
  return (int)value;
}

double json_get_double_or(const JsonValue *object, const char *key,
                          double fallback) {
  const JsonValue *field = json_object_get(object, key);
  if (!field || !cJSON_IsNumber(as_cjson(field))) {
    return fallback;
  }
  return as_cjson(field)->valuedouble;
}

const char *json_get_string_or_null(const JsonValue *object, const char *key) {
  const JsonValue *field = json_object_get(object, key);
  if (!field || !cJSON_IsString(as_cjson(field))) {
    return NULL;
  }
  return as_cjson(field)->valuestring;
}

// --- Serialization ---------------------------------------------------------

static void write_separator(StringBuilder *sb, bool *first) {
  if (*first) {
    *first = false;
  } else {
    string_builder_add_string(sb, ",");
  }
}

// The escape for a byte JSON requires escaped, or NULL for one it does not.
static const char *json_escape(unsigned char byte) {
  switch (byte) {
  case '"':
    return "\\\"";
  case '\\':
    return "\\\\";
  case '\n':
    return "\\n";
  case '\r':
    return "\\r";
  case '\t':
    return "\\t";
  default:
    return NULL;
  }
}

// Result bodies run to tens of megabytes, so each run of bytes that need no
// escape goes in with one append.
void json_write_quoted(StringBuilder *sb, const char *value) {
  string_builder_add_string(sb, "\"");
  const char *run = value;
  const char *cursor = value;
  for (; *cursor; cursor++) {
    const unsigned char byte = (unsigned char)*cursor;
    const char *escape = json_escape(byte);
    if (!escape && byte >= 0x20) {
      continue;
    }
    string_builder_add_bytes(sb, run, (size_t)(cursor - run));
    if (escape) {
      string_builder_add_string(sb, escape);
    } else {
      string_builder_add_formatted_string(sb, "\\u%04x", byte);
    }
    run = cursor + 1;
  }
  string_builder_add_bytes(sb, run, (size_t)(cursor - run));
  string_builder_add_string(sb, "\"");
}

void json_write_object_start(StringBuilder *sb) {
  string_builder_add_string(sb, "{");
}

void json_write_object_end(StringBuilder *sb) {
  string_builder_add_string(sb, "}");
}

void json_write_raw_key(StringBuilder *sb, const char *key, bool *first) {
  write_separator(sb, first);
  json_write_quoted(sb, key);
  string_builder_add_string(sb, ":");
}

void json_write_array_start(StringBuilder *sb, const char *key, bool *first) {
  json_write_raw_key(sb, key, first);
  string_builder_add_string(sb, "[");
}

void json_write_array_end(StringBuilder *sb) {
  string_builder_add_string(sb, "]");
}

void json_write_bool_field(StringBuilder *sb, const char *key, bool value,
                           bool *first) {
  json_write_raw_key(sb, key, first);
  string_builder_add_string(sb, value ? "true" : "false");
}

void json_write_int_field(StringBuilder *sb, const char *key, int64_t value,
                          bool *first) {
  json_write_raw_key(sb, key, first);
  string_builder_add_formatted_string(sb, "%lld", (long long)value);
}

void json_write_double_field(StringBuilder *sb, const char *key, double value,
                             bool *first) {
  json_write_raw_key(sb, key, first);
  // Fixed notation under the C locale: %g would emit exponents the server's
  // JSON reader accepts but which read badly, and a comma decimal separator
  // under a different locale would be invalid JSON outright.
  string_builder_add_formatted_string(sb, "%.6f", value);
}

void json_write_string_field(StringBuilder *sb, const char *key,
                             const char *value, bool *first) {
  json_write_raw_key(sb, key, first);
  json_write_quoted(sb, value ? value : "");
}
