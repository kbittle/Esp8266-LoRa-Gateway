#include "jsonw.h"
#include <stdio.h>
#include <string.h>

static void put(jw_t *w, const char *s, size_t n) {
    if (w->overflow) return;
    if (w->len + n + 1 > w->cap) {
        w->overflow = true;
        return;
    }
    memcpy(w->buf + w->len, s, n);
    w->len += n;
    w->buf[w->len] = '\0';
}

static void puts_(jw_t *w, const char *s) { put(w, s, strlen(s)); }

static void put_escaped(jw_t *w, const char *s, size_t n) {
    put(w, "\"", 1);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '"':  put(w, "\\\"", 2); break;
            case '\\': put(w, "\\\\", 2); break;
            case '\n': put(w, "\\n", 2); break;
            case '\r': put(w, "\\r", 2); break;
            case '\t': put(w, "\\t", 2); break;
            default:
                if (c < 0x20) {
                    char esc[7];
                    snprintf(esc, sizeof(esc), "\\u%04x", c);
                    put(w, esc, 6);
                } else {
                    put(w, (const char *)&s[i], 1);
                }
        }
    }
    put(w, "\"", 1);
}

/* Comma + optional key before a value. */
static void prefix(jw_t *w, const char *key) {
    if (w->depth > 0) {
        if (w->need_comma[w->depth - 1]) put(w, ",", 1);
        w->need_comma[w->depth - 1] = true;
    }
    if (key) {
        put_escaped(w, key, strlen(key));
        put(w, ":", 1);
    }
}

void jw_init(jw_t *w, char *buf, size_t cap) {
    memset(w, 0, sizeof(*w));
    w->buf = buf;
    w->cap = cap;
    if (cap > 0) buf[0] = '\0';
    else w->overflow = true;
}

static void open_(jw_t *w, const char *key, const char *bracket) {
    prefix(w, key);
    puts_(w, bracket);
    if (w->depth >= JW_MAX_DEPTH) {
        w->overflow = true;
        return;
    }
    w->need_comma[w->depth++] = false;
}

static void close_(jw_t *w, const char *bracket) {
    if (w->depth <= 0) {
        w->overflow = true;
        return;
    }
    w->depth--;
    puts_(w, bracket);
}

void jw_obj_begin(jw_t *w, const char *key) { open_(w, key, "{"); }
void jw_obj_end(jw_t *w) { close_(w, "}"); }
void jw_arr_begin(jw_t *w, const char *key) { open_(w, key, "["); }
void jw_arr_end(jw_t *w) { close_(w, "]"); }

void jw_strn(jw_t *w, const char *key, const char *val, size_t n) {
    prefix(w, key);
    if (val) put_escaped(w, val, n);
    else puts_(w, "null");
}

void jw_str(jw_t *w, const char *key, const char *val) {
    jw_strn(w, key, val, val ? strlen(val) : 0);
}

void jw_int(jw_t *w, const char *key, long val) {
    char num[24];
    prefix(w, key);
    snprintf(num, sizeof(num), "%ld", val);
    puts_(w, num);
}

void jw_uint(jw_t *w, const char *key, unsigned long val) {
    char num[24];
    prefix(w, key);
    snprintf(num, sizeof(num), "%lu", val);
    puts_(w, num);
}

void jw_bool(jw_t *w, const char *key, bool val) {
    prefix(w, key);
    puts_(w, val ? "true" : "false");
}

void jw_null(jw_t *w, const char *key) {
    prefix(w, key);
    puts_(w, "null");
}

const char *jw_result(jw_t *w) {
    return (w->overflow || w->depth != 0) ? NULL : w->buf;
}
