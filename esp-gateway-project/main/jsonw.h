#ifndef JSONW_H
#define JSONW_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Minimal streaming JSON writer into a caller-provided buffer.
 *
 * cJSON is only used for parsing: the SDK's cJSON prints every number with "%g",
 * which the newlib-nano printf used by this project does not support. This writer
 * only emits integers, booleans, null and properly escaped strings.
 *
 * Pass key = NULL for values inside arrays or for the top-level value.
 */
#define JW_MAX_DEPTH 8

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool overflow;
    int depth;
    bool need_comma[JW_MAX_DEPTH];
} jw_t;

void jw_init(jw_t *w, char *buf, size_t cap);
void jw_obj_begin(jw_t *w, const char *key);
void jw_obj_end(jw_t *w);
void jw_arr_begin(jw_t *w, const char *key);
void jw_arr_end(jw_t *w);
void jw_str(jw_t *w, const char *key, const char *val);   /* NULL -> null */
void jw_strn(jw_t *w, const char *key, const char *val, size_t n);
void jw_int(jw_t *w, const char *key, long val);
void jw_uint(jw_t *w, const char *key, unsigned long val);
void jw_bool(jw_t *w, const char *key, bool val);
void jw_null(jw_t *w, const char *key);

/** NUL-terminated result, or NULL if the buffer was too small or nesting unbalanced. */
const char *jw_result(jw_t *w);

#ifdef __cplusplus
}
#endif

#endif // JSONW_H
